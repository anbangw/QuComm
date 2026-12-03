#include "dqc/routing/communication.hpp"
#include <algorithm>
#include <numeric>
#include <tuple>

namespace dqc {
void design_buffers(const Circuit& c, const std::vector<Collective>& blocks, Device& d, Mapping& m) {
    const Id k = d.size();
    std::vector<Id> order(k);
    std::vector<std::uint64_t> traffic(k);
    std::vector<std::vector<Id>> affected(k);
    for (const auto& g : c.gates)
        if (remote(c, g, m))
            for (Id q : c.args(g))
                ++traffic[m[q]];
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](Id a, Id b) { return traffic[a] > traffic[b]; });
    for (Id n : order) {
        // Remapping in an earlier node can change which ideal blocks touch n.
        auto& ids = affected[n];
        for (Id i = 0; i < blocks.size(); ++i)
            if (blocks[i].nonlocal && std::any_of(blocks[i].wires.begin(), blocks[i].wires.end(),
                                                  [&](Id q) { return m[q] == n; }))
                ids.push_back(i);
        while (d.buffers[n] + 1 < d.data[n]) {
            std::int64_t reduction = 0;
            for (Id i : ids) {
                auto& w = blocks[i].wires;
                Id old = fusion_cost(w, m, d);
                ++d.buffers[n];
                reduction += old - fusion_cost(w, m, d);
                --d.buffers[n];
            }
            if (reduction <= 0)
                break;
            if (!reserve_buffer_slot(c, d, m, n, reduction))
                break;
        }
    }
}

bool reserve_buffer_slot(const Circuit& c, Device& d, Mapping& map, Id n, std::int64_t max_increase) {
    if (d.data[n] - d.buffers[n] <= 1)
        return false;
    std::vector<Id> used = d.buffers;
    for (Id j : map)
        ++used[j];
    if (used[n] == d.data[n]) {
        std::vector<std::int64_t> affinity(size_t(c.qubits) * d.size());
        for (auto& g : c.gates)
            if (g.op != Op::Barrier && g.count > 1) {
                auto w = c.args(g);
                for (Id q : w)
                    if (map[q] == n) {
                        Id other = none;
                        bool uniform = true;
                        for (Id r : w)
                            if (q != r) {
                                if (other == none)
                                    other = map[r];
                                else
                                    uniform &= other == map[r];
                            }
                        if (uniform)
                            ++affinity[size_t(q) * d.size() + other];
                    }
            }
        // Equal-cut moves prefer a nearby node and keep contiguous ranges intact.
        auto best = std::tuple{std::numeric_limits<std::int64_t>::max(),
                               std::numeric_limits<double>::infinity(), 0};
        Id victim = none, dest = none;
        for (Id q = 0; q < c.qubits; ++q)
            if (map[q] == n)
                for (Id j = 0; j < d.size(); ++j)
                    if (used[j] < d.data[j]) {
                        auto delta =
                            affinity[size_t(q) * d.size() + n] - affinity[size_t(q) * d.size() + j];
                        int fragment = 0;
                        if (q > 0)
                            fragment += (map[q - 1] == n) - (map[q - 1] == j);
                        if (q + 1 < c.qubits)
                            fragment += (map[q + 1] == n) - (map[q + 1] == j);
                        auto score = std::tuple{delta, d.dist(n, j), fragment};
                        if (score < best) {
                            best = score;
                            victim = q;
                            dest = j;
                        }
                    }
        if (victim == none || std::get<0>(best) > max_increase)
            return false;
        map[victim] = dest;
    }
    ++d.buffers[n];
    return true;
}
// Each incoming subtree holds a coherent predicate until its parent's
// operation completes. Several adjacent relays can require buffers together.
bool design_parity_buffers(const Circuit& c, Device& d, Mapping& map) {
    bool changed = false;
    for (Id pass = 0; pass < d.size(); ++pass) {
        std::vector<Id> need(d.size());
        for (auto& g : c.gates)
            if (g.op == Op::MCX) {
                auto w = c.args(g);
                Id root = map[w.back()];
                std::vector<bool> edge(d.size());
                std::vector<Id> incoming(d.size());
                for (Id q : w.first(w.size() - 1)) {
                    Id n = map[q];
                    while (n != root && !edge[n]) {
                        edge[n] = true;
                        n = d.step(n, root);
                        ++incoming[n];
                    }
                }
                for (Id n = 0; n < d.size(); ++n)
                    need[n] = std::max(need[n], incoming[n] + Id(edge[n]));
            }
        bool added = false;
        for (Id n = 0; n < d.size(); ++n)
            while (need[n] > d.ports[n] + d.buffers[n]) {
                if (!reserve_buffer_slot(c, d, map, n))
                    break;
                changed = added = true;
            }
        if (!added)
            break;
    }
    return changed;
}

std::vector<Id> relay_priority(const Circuit& c, const Device& d, const Mapping& map) {
    if (std::find(d.ports.begin(), d.ports.end(), 1) == d.ports.end())
        return {};
    std::vector<std::uint64_t> traffic(d.size());
    for (const auto& g : c.gates)
        if (g.count > 1 && g.op != Op::Barrier) {
            auto wires = c.args(g);
            Id a = map[wires.front()];
            for (Id q : wires.subspan(1))
                if (Id b = map[q]; a != b) {
                    ++traffic[a];
                    for (Id n = a; n != b;) {
                        n = d.step(n, b);
                        ++traffic[n];
                    }
                }
        }
    std::vector<Id> order(d.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](Id a, Id b) { return traffic[a] > traffic[b]; });
    return order;
}
// Open a vacancy through consecutive logical partitions. A spill displaces
// the next boundary wire, instead of moving one wire past many interacting
// partitions to the first empty node. All allocated storage counts against data.
bool pack_visit_buffers(Device& d, Mapping& map, Id relay_slots, std::span<const Id> ceilings) {
    std::vector<std::vector<Id>> residents(d.size());
    std::vector<Id> order;
    for (Id q = 0; q < map.size(); ++q) {
        if (residents[map[q]].empty())
            order.push_back(map[q]);
        residents[map[q]].push_back(q);
    }
    if (order.size() < 2)
        return false;
    auto buffers = d.buffers;
    auto reserve = [&](Id n, Id needed) {
        if (!ceilings.empty())
            needed = std::min(needed, ceilings[n]);
        buffers[n] = std::max(buffers[n], std::min(needed, d.data[n] - 1));
    };
    const Id first = order.front(), last = order.back();
    for (Id n : order) {
        Id needed = n == first ? 1 : d.ports[n] == 1 ? relay_slots : 0;
        reserve(n, needed);
    }
    if (buffers == d.buffers)
        return false;
    std::vector<Id> vacant;
    for (Id n = 0; n < d.size(); ++n)
        if (residents[n].empty())
            vacant.push_back(n);
    std::stable_sort(vacant.begin(), vacant.end(),
                     [&](Id a, Id b) { return d.dist(last, a) < d.dist(last, b); });
    order.insert(order.end(), vacant.begin(), vacant.end());
    std::vector<Id> spill;
    Mapping next = map;
    for (Id n : order) {
        spill.insert(spill.end(), residents[n].begin(), residents[n].end());
        if (residents[n].empty() && !spill.empty() && d.ports[n] == 1)
            reserve(n, relay_slots);
        auto used = std::min<size_t>(spill.size(), d.data[n] - buffers[n]);
        for (size_t i = 0; i < used; ++i)
            next[spill[i]] = n;
        spill.erase(spill.begin(), spill.begin() + used);
    }
    if (!spill.empty())
        return false;
    map = std::move(next);
    d.buffers = std::move(buffers);
    return true;
}
} // namespace dqc
