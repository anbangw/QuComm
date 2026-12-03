#include "compiler/backend.hpp"
#include <algorithm>
#include <map>

namespace dqc {
namespace {
struct Cleanup {
    Id slot, parent;
    std::vector<Id> inputs;
};
void conjunction(Machine& m, std::vector<Id> args, Id target) {
    args.push_back(target);
    m.local(args.size() == 2 ? Op::CX : Op::MCX, args);
}
struct InsufficientWorkspace {};
} // namespace
// Use transactions because a later subtree can run out of clean local scratch.
// The caller can then lower the original gate exactly with borrowed data wires.
bool route_parities(const Circuit& c, std::span<const Id> ids, Machine& machine) {
    Machine m = machine.trial();
    using Key = std::pair<Id, std::vector<Id>>;
    std::map<Key, Id> cache;
    std::vector<Cleanup> undo;
    try {
        for (Id id : ids) {
            m.current_gate = id;
            auto w = c.args(c.gates[id]);
            Id target = m.primary[w.back()], root = m.node[target];
            // A previously cached conjunction must be uncomputed before a control is written.
            for (const auto& [key, slot] : cache)
                if (std::binary_search(key.second.begin(), key.second.end(), w.back()))
                    throw InsufficientWorkspace{};
            const Id k = m.device.size();
            std::vector<std::vector<Id>> signals(k), controls(k);
            for (Id q : w.first(w.size() - 1)) {
                Id n = m.node[m.primary[q]];
                signals[n].push_back(m.primary[q]);
                controls[n].push_back(q);
            }
            std::vector<Id> order(k);
            for (Id n = 0; n < k; ++n)
                order[n] = n;
            std::stable_sort(order.begin(), order.end(),
                             [&](Id a, Id b) { return m.device.dist(a, root) > m.device.dist(b, root); });
            for (Id n : order) {
                auto& qs = controls[n];
                auto& wires = signals[n];
                if (qs.empty())
                    continue;
                if (n == root) {
                    conjunction(m, wires, target);
                    continue;
                }
                Id next = m.device.step(n, root);
                std::sort(qs.begin(), qs.end());
                Key key{next, qs};
                auto hit = cache.find(key);
                Id sent;
                if (hit != cache.end())
                    sent = hit->second;
                else {
                    if (m.spare_port(n) == none || m.spare_port(next) == none)
                        throw InsufficientWorkspace{};
                    if (wires.size() == 1) {
                        sent = m.share_neighbor(wires.front(), next);
                        undo.push_back({sent, wires.front(), {}});
                    } else {
                        sent = m.share_product_neighbor(wires, next);
                        undo.push_back({sent, none, wires});
                    }
                    cache.emplace(std::move(key), sent);
                }
                signals[next].push_back(sent);
                controls[next].insert(controls[next].end(), qs.begin(), qs.end());
            }
        }
        for (auto it = undo.rbegin(); it != undo.rend(); ++it) {
            if (it->parent != none)
                m.unshare(it->parent, it->slot);
            else
                m.unshare_product(it->inputs, it->slot);
        }
    } catch (const InsufficientWorkspace&) {
        return false;
    }
    machine.commit(std::move(m));
    return true;
}

void detail::predicate_x(Machine& m, std::span<const Id> inputs, Id target) {
    Id a = m.node[inputs[0]], b = m.node[target];
    if (a == b) {
        if (inputs.size() == 1)
            m.local(Op::CX, {inputs[0], target});
        else
            conjunction(m, {inputs.begin(), inputs.end()}, target);
        return;
    }
    // A dirty relay can transmit a controlled NOT with four CNOT sweeps.
    // Only the first edge is controlled by the origin's entire predicate.
    std::vector<Id> points{inputs[0]};
    for (Id n = m.device.step(a, b); n != b; n = m.device.step(n, b))
        points.push_back(m.data[n].front());
    points.push_back(target);
    auto edge = [&](size_t i) {
        Id src = points[i], dst = points[i + 1];
        bool product = i == 0 && inputs.size() > 1;
        Id copy =
            product ? m.share_product_neighbor(inputs, m.node[dst]) : m.share_neighbor(src, m.node[dst]);
        m.local(Op::CX, {copy, dst});
        if (product)
            m.unshare_product(inputs, copy);
        else
            m.unshare(src, copy);
    };
    size_t last = points.size() - 1;
    for (size_t i = 0; i < last; ++i)
        edge(i);
    for (size_t i = last - 1; i > 0; --i)
        edge(i - 1);
    for (size_t i = 1; i < last; ++i)
        edge(i);
    for (size_t i = last - 1; i > 1; --i)
        edge(i - 1);
}
bool route_independent_parities(const Circuit& c, std::span<const Id> ids, Machine& machine) {
    Machine m = machine.trial();
    for (Id id : ids) {
        const auto wires = c.args(c.gates[id]);
        Id target = m.primary[wires.back()], root = m.node[target];
        m.current_gate = id;
        std::vector<std::vector<Id>> groups(m.device.size());
        for (Id q : wires.first(wires.size() - 1))
            groups[m.node[m.primary[q]]].push_back(m.primary[q]);
        Id incoming = 0;
        bool bridge = true;
        for (Id n = 0; n < m.device.size(); ++n)
            if (n != root && !groups[n].empty()) {
                ++incoming;
                for (Id j = m.device.step(n, root); j != root; j = m.device.step(j, root))
                    bridge &= m.free_count(j) >= 2;
            }
        if (bridge && incoming <= m.free_count(root)) {
            std::vector<Id> signals = groups[root];
            std::vector<std::pair<Id, Id>> copies;
            for (Id n = 0; n < m.device.size(); ++n)
                if (n != root && !groups[n].empty()) {
                    auto& g = groups[n];
                    Id sent = g.size() == 1 ? m.share(g[0], root) : m.share_product(g, root);
                    copies.emplace_back(n, sent);
                    signals.push_back(sent);
                }
            conjunction(m, signals, target);
            for (auto [n, s] : copies) {
                if (groups[n].size() == 1)
                    m.unshare(groups[n][0], s);
                else
                    m.unshare_product(groups[n], s);
            }
            continue;
        }
        // Use clean local data as reversible computation work wires. Each
        // arriving cat copy is consumed immediately, freeing the optical port.
        Id host = none;
        double best = std::numeric_limits<double>::infinity();
        for (Id n = 0; n < m.device.size(); ++n) {
            Id need = n != root;
            double cost = m.device.dist(n, root);
            for (Id j = 0; j < groups.size(); ++j)
                if (j != n && !groups[j].empty()) {
                    ++need;
                    cost += m.device.dist(j, n);
                }
            size_t clean = std::count_if(m.data[n].begin(), m.data[n].end(),
                                         [&](Id s) { return m.status[s] == Slot::Empty; });
            if (clean >= need && cost < best) {
                host = n;
                best = cost;
            }
        }
        if (host == none)
            return false;
        std::vector<Id> inputs = groups[host];
        std::vector<std::pair<Id, Id>> temps;
        for (Id n = 0; n < groups.size(); ++n)
            if (n != host && !groups[n].empty()) {
                Id tmp = m.clean_data(host);
                m.set_status(tmp, Slot::Live);
                detail::predicate_x(m, groups[n], tmp);
                temps.emplace_back(n, tmp);
                inputs.push_back(tmp);
            }
        if (host == root)
            conjunction(m, inputs, target);
        else {
            Id temp = m.clean_data(host);
            m.set_status(temp, Slot::Live);
            conjunction(m, inputs, temp);
            detail::predicate_x(m, std::span(&temp, 1), target);
            conjunction(m, inputs, temp);
            m.set_status(temp, Slot::Empty);
        }
        for (auto i = temps.rbegin(); i != temps.rend(); ++i) {
            detail::predicate_x(m, groups[i->first], i->second);
            m.set_status(i->second, Slot::Empty);
        }
    }
    machine.commit(std::move(m));
    return true;
}
} // namespace dqc
