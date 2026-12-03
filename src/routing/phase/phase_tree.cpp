#include "dqc/routing/communication.hpp"
#include "routing/topology/mesh_tree.hpp"
#include <algorithm>
#include <numeric>
#include <tuple>

namespace dqc {
bool route_phase_tree(const Circuit& c, Id id, Machine& m) {
    if (c.gates[id].op != Op::MCX)
        return false;
    auto wires = c.args(c.gates[id]);
    Id target = m.primary[wires.back()], target_node = m.node[target], k = m.device.size();
    std::vector<std::vector<Id>> signals(k);
    std::vector<Id> terminals;
    for (Id q : wires) {
        Id slot = m.primary[q], n = m.node[slot];
        if (signals[n].empty())
            terminals.push_back(n);
        signals[n].push_back(slot);
    }
    if (terminals.size() == 1) {
        m.local(Op::MCX, signals[target_node]);
        return true;
    }
    // H on the target makes all operands symmetric Z predicates. The final
    // phase may be applied at a meeting point before the original destination.
    std::vector<Id> roots;
    if (k <= 16) {
        roots.resize(k);
        std::iota(roots.begin(), roots.end(), 0);
    } else {
        auto eccentricity = [&](Id n) {
            double cost = 0;
            for (Id t : terminals)
                cost += m.device.dist(n, t);
            return cost;
        };
        Id center = target_node;
        double best = eccentricity(center);
        for (Id n = 0; n < k; ++n)
            if (double cost = eccentricity(n); cost < best) {
                best = cost;
                center = n;
            }
        roots = {target_node};
        if (center != target_node)
            roots.push_back(center);
    }
    detail::MeshTree best;
    std::tuple<size_t, Id, size_t> best_score{std::numeric_limits<size_t>::max(), none, 0};
    for (Id root : roots) {
        auto tree = detail::terminal_tree(m.device, root, terminals);
        bool fits = true;
        Id depth = 0;
        std::vector<Id> level(k);
        for (Id n : tree.order) {
            size_t need = tree.children[n].size() + (n != root);
            if (need > m.free_count(n) || m.spare_port(n) == none) {
                fits = false;
                break;
            }
            if (n != root) {
                level[n] = level[tree.parent[n]] + 1;
                depth = std::max(depth, level[n]);
            }
        }
        auto score =
            std::tuple{tree.order.size(), depth, signals[root].size() + tree.children[root].size()};
        if (fits && score < best_score) {
            best_score = score;
            best = std::move(tree);
        }
    }
    if (best.order.empty())
        return false;
    m.current_gate = id;
    m.local(Op::H, {target});
    std::vector<Id> sent(k);
    Id root = best.order[0];
    for (auto it = best.order.rbegin(); it != best.order.rend(); ++it) {
        Id n = *it;
        if (n == root)
            break;
        auto& group = signals[n];
        Id to = best.parent[n];
        sent[n] = m.share_product_neighbor(group, to);
        signals[to].push_back(sent[n]);
    }
    auto& operands = signals[root];
    if (operands.size() == 1)
        m.local(Op::Z, operands);
    else if (operands.size() == 2)
        m.local(Op::CZ, operands);
    else {
        Id last = operands.back();
        m.local(Op::H, {last});
        m.local(Op::MCX, operands);
        m.local(Op::H, {last});
    }
    for (Id n : best.order)
        if (n != root)
            m.unshare_product(signals[n], sent[n]);
    m.local(Op::H, {target});
    return true;
}
} // namespace dqc
