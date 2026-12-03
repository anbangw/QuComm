#pragma once
#include "dqc/runtime/machine.hpp"

namespace dqc::detail {
// Toggle targets and any Steiner anchors by the root bit. A second wave
// restores the anchors after applying diagonal phases to the requested targets.
class DirtyFanout {
  public:
    DirtyFanout(Machine&, Id source, std::span<const Id> targets,
                std::span<const std::pair<Id, Id>> tree_edges);
    void emit() const;

  private:
    Machine& machine;
    Id source;
    std::vector<std::pair<Id, Id>> edges;
};
} // namespace dqc::detail
