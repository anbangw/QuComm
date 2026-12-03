#include "routing/fanout/dirty_fanout.hpp"

namespace dqc::detail {
DirtyFanout::DirtyFanout(Machine& m, Id root, std::span<const Id> targets,
                         std::span<const std::pair<Id, Id>> tree_edges)
    : machine(m), source(root) {
    std::vector<std::vector<Id>> local(m.device.size());
    for (Id slot : targets)
        local[m.node[slot]].push_back(slot);
    auto local_tree = [&](const std::vector<Id>& group) {
        for (size_t i = 1; i < group.size(); ++i)
            edges.emplace_back(group[(i - 1) / 2], group[i]);
    };
    std::vector<Id> anchor(m.device.size());
    Id home = m.node[root];
    anchor[home] = root;
    auto& root_targets = local[home];
    root_targets.insert(root_targets.begin(), root);
    local_tree(root_targets);
    for (auto [parent, node] : tree_edges) {
        auto& group = local[node];
        Id relay = group.empty() ? m.data[node].front() : group.front();
        anchor[node] = relay;
        edges.emplace_back(anchor[parent], relay);
        local_tree(group);
    }
}
void DirtyFanout::emit() const {
    auto cx = [&](Id a, Id b) {
        if (machine.node[a] == machine.node[b]) {
            machine.local(Op::CX, {a, b});
        } else {
            Id copy = machine.share_neighbor(a, machine.node[b]);
            machine.local(Op::CX, {copy, b});
            machine.unshare(a, copy);
        }
    };
    // On every non-root edge the child's two CXs see the original and
    // toggled parent. Their XOR is the root bit, independent of initial data.
    for (auto it = edges.rbegin(); it != edges.rend(); ++it)
        if (it->first != source)
            cx(it->first, it->second);
    for (auto [a, b] : edges)
        cx(a, b);
}
} // namespace dqc::detail
