#include "routing/phase/phase_cut.hpp"
#include "routing/topology/mesh_tree.hpp"
#include <algorithm>
#include <map>
#include <tuple>

namespace dqc::detail {
std::optional<PhaseCut> plan_phase_cut(const Circuit& c, const Machine& m, bool keep_members) {
    // A complete ordered phase ladder permits estimating whole groups of
    // visits without a quadratic interaction scan for every possible cut.
    const std::uint64_t pairs = std::uint64_t(c.qubits) * (c.qubits - 1) / 2;
    if (m.device.size() < 3 || pairs > c.gates.size())
        return {};
    bool storage = false;
    for (Id n = 0; n < m.device.size() && !storage; ++n)
        storage = m.free_count(n) >= 2 || m.clean_data(n) != none;
    if (!storage)
        return {};
    PhaseCut plan;
    std::vector<Id> group(c.qubits, none), row(c.qubits, none), nodes, begin;
    std::vector<Id> node_group(m.device.size(), none);
    for (Id i = 0; i < c.gates.size(); ++i) {
        const auto& g = c.gates[i];
        if (g.count == 1 && axis(g.op, 0, 1) != Axis::Z) {
            Id q = g.wire[0], n = m.node[m.primary[q]];
            if (g.op != Op::H || row[q] != none)
                return {};
            if (nodes.empty() || n != nodes.back()) {
                if (node_group[n] != none)
                    return {};
                node_group[n] = Id(nodes.size());
                nodes.push_back(n);
                begin.push_back(Id(plan.rows.size()));
            }
            group[q] = node_group[n];
            row[q] = Id(plan.rows.size());
            plan.rows.push_back({q, i, {}, {}, {}});
        }
    }
    if (plan.rows.size() != c.qubits || nodes.size() < 3)
        return {};
    begin.push_back(c.qubits);
    std::vector<std::uint64_t> seen((pairs + 63) / 64);
    std::uint64_t found = 0;
    for (Id i = 0; i < c.gates.size(); ++i) {
        const auto& g = c.gates[i];
        if (g.count == 1)
            continue;
        if (g.count != 2 || axis(g.op, 1, 2) != Axis::Z)
            return {};
        Id a = g.wire[0], b = g.wire[1];
        if (row[a] > row[b])
            std::swap(a, b);
        if (plan.rows[row[a]].fence >= i || plan.rows[row[b]].fence <= i)
            return {};
        auto [lo, hi] = std::minmax(a, b);
        auto key = std::uint64_t(hi) * (hi - 1) / 2 + lo;
        auto mask = std::uint64_t(1) << (key % 64);
        found += !(seen[key / 64] & mask);
        seen[key / 64] |= mask;
    }
    if (found != pairs)
        return {};

    const Id groups = Id(nodes.size());
    std::vector<std::vector<Id>> adjacent(groups);
    std::vector<Id> room(groups);
    for (Id h = 0; h < groups; ++h) {
        Id n = nodes[h];
        room[h] = m.free_count(n);
        for (Id s : m.data[n])
            room[h] += m.status[s] == Slot::Empty;
        for (Id j = h + 1; j < groups; ++j)
            if (m.device.adjacent(nodes[j], n))
                adjacent[h].push_back(j);
    }
    Id split = 0;
    std::uint64_t best = std::numeric_limits<std::uint64_t>::max();
    std::vector<Id> assigned(c.qubits, none), used(groups);
    // Price the same physical multicast used during emission. An interval
    // crossing the end of a mesh row may require additional Steiner nodes.
    struct Cost {
        Id edges = 0;
        std::vector<Id> forwarding;
    };
    std::map<std::tuple<Id, Id, Id>, Cost> costs;
    std::map<std::pair<Id, Id>, Id> extension_costs;
    auto cost = [&](Id root, Id lo, Id hi) -> const Cost& {
        auto [it, fresh] = costs.try_emplace({root, lo, hi});
        if (fresh && lo < hi) {
            if (groups > 32) {
                // Endpoint count is a cheap estimate on large fabrics. The
                // compiler still compares the fully emitted physical schedules.
                it->second.edges = hi - lo;
                return it->second;
            }
            auto tree = terminal_tree(m.device, nodes[root], std::span(nodes).subspan(lo, hi - lo));
            it->second.edges = Id(tree.order.size() - 1);
            for (Id n : std::span(tree.order).subspan(1))
                if (node_group[n] != none && !tree.children[n].empty())
                    it->second.forwarding.push_back(node_group[n]);
        }
        return it->second;
    };
    // Bound placement exploration on large distributed machines.
    Id stride = 1 + (groups - 1) / 32;
    for (Id cut = 1; cut < groups; cut += stride) {
        std::uint64_t score = 0;
        std::vector<Id> reserve(cut, groups > 32 ? 2 : 1);
        for (Id j = 0; j < groups; ++j) {
            const auto& tree = j < cut ? cost(j, j + 1, cut) : cost(j, 0, j);
            score += std::uint64_t(begin[j + 1] - begin[j]) * tree.edges;
            if (j < cut)
                for (Id relay : tree.forwarding)
                    if (relay < cut)
                        reserve[relay] = 2;
            used[j] = begin[j];
        }
        std::vector<std::pair<Id, Id>> visitors;
        // One prepositioned suffix control covers each prefix group up to
        // the hub. Charge its adjacent Bell pair and fill the latest hubs first.
        for (Id h = cut - 1; h > 0; --h) {
            Id slots = room[h] - std::min(room[h], reserve[h]);
            for (Id j : adjacent[h]) {
                if (j < cut)
                    continue;
                Id before = cost(j, 0, j).edges, after = 1 + cost(j, h + 1, j).edges;
                if (keep_members && groups <= 32) {
                    auto [it, fresh] = extension_costs.try_emplace({j, h});
                    if (fresh) {
                        auto remaining = std::span(nodes).subspan(h + 1, j - h - 1);
                        auto tree = terminal_forest(m.device, std::array{nodes[j], nodes[h]}, remaining);
                        it->second = 1 + Id(tree.order.size()) - 2;
                    }
                    after = it->second;
                }
                if (after >= before)
                    continue;
                Id count = std::min(slots, begin[j + 1] - used[j]);
                for (Id end = used[j] + count; used[j] < end; ++used[j])
                    visitors.emplace_back(plan.rows[used[j]].wire, nodes[h]);
                score -= std::uint64_t(count) * (before - after);
                slots -= count;
                if (!slots)
                    break;
            }
        }
        if (score < best && !visitors.empty()) {
            best = score;
            split = cut;
            plan.visitors = std::move(visitors);
        }
    }
    if (!split)
        return {};
    plan.boundary = begin[split];
    for (auto [q, hub] : plan.visitors)
        assigned[q] = node_group[hub];
    for (Id i = 0; i < c.gates.size(); ++i) {
        const auto& g = c.gates[i];
        Id a = g.wire[0];
        if (g.count == 1) {
            auto& r = plan.rows[row[a]];
            if (i != r.fence)
                (i < r.fence ? r.before : r.after).push_back(i);
        } else {
            Id b = g.wire[1];
            if (row[a] > row[b])
                std::swap(a, b);
            bool early = group[b] < split || (assigned[b] != none && group[a] <= assigned[b]);
            plan.rows[row[early ? a : b]].phases.push_back(i);
        }
    }
    return plan;
}
} // namespace dqc::detail
