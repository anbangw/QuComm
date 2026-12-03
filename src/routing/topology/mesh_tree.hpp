#pragma once
#include "dqc/runtime/machine.hpp"

namespace dqc::detail {
struct MeshTree {
    std::vector<Id> parent, order;
    std::vector<std::vector<Id>> children;
};
// Connect terminal sites to an existing subtree. Already shared edges are free.
// branch_cost prices a relay that has too few spare slots to forward a copy.
MeshTree terminal_tree(const Device&, Id root, std::span<const Id> terminals, double branch_cost = 4);
// Existing members are already connected by their GHZ state.
MeshTree terminal_forest(const Device&, std::span<const Id> roots, std::span<const Id> terminals,
                         double branch_cost = 4);
} // namespace dqc::detail
