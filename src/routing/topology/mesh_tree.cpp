#include "routing/topology/mesh_tree.hpp"
#include <algorithm>
#include <queue>

namespace dqc::detail {
MeshTree terminal_tree(const Device& d, Id root, std::span<const Id> terminals, double branch_cost) {
    return terminal_forest(d, std::span(&root, 1), terminals, branch_cost);
}
MeshTree terminal_forest(const Device& d, std::span<const Id> roots, std::span<const Id> terminals,
                         double branch_cost) {
    MeshTree tree{std::vector<Id>(d.size(), none), {}, std::vector<std::vector<Id>>(d.size())};
    for (Id root : roots)
        if (tree.parent[root] == none) {
            tree.parent[root] = root;
            tree.order.push_back(root);
        }
    std::vector<bool> needed(d.size());
    for (Id n : terminals)
        needed[n] = tree.parent[n] == none;
    using Entry = std::pair<double, Id>;
    std::vector<double> distance(d.size());
    std::vector<Id> previous(d.size()), chain;
    while (std::find(needed.begin(), needed.end(), true) != needed.end()) {
        std::fill(distance.begin(), distance.end(), std::numeric_limits<double>::infinity());
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
        for (Id n : tree.order) {
            distance[n] = 0;
            queue.emplace(0, n);
        }
        Id end = none;
        while (!queue.empty()) {
            auto [cost, n] = queue.top();
            queue.pop();
            if (cost > distance[n])
                continue;
            if (needed[n]) {
                end = n;
                break;
            }
            double penalty = tree.parent[n] != n && d.ports[n] + d.buffers[n] == 1 ? branch_cost : 0;
            auto relax = [&](Id j, double weight) {
                double candidate = cost + weight + penalty;
                if (candidate < distance[j]) {
                    distance[j] = candidate;
                    previous[j] = n;
                    queue.emplace(candidate, j);
                }
            };
            if (d.links.empty()) {
                for (Id j = 0; j < d.size(); ++j)
                    if (n != j && d.step(n, j) == j)
                        relax(j, d.dist(n, j));
            } else {
                for (auto [j, weight] : d.links[n])
                    relax(j, weight);
            }
        }
        chain.clear();
        while (tree.parent[end] == none) {
            chain.push_back(end);
            end = previous[end];
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            Id n = *it;
            tree.parent[n] = end;
            tree.children[end].push_back(n);
            tree.order.push_back(n);
            needed[n] = false;
            end = n;
        }
    }
    return tree;
}
} // namespace dqc::detail
