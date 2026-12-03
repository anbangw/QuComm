#pragma once
#include "dqc/runtime/machine.hpp"

namespace dqc::detail {
// Emit commuting phase gadgets using one Cat control per local lane.
class CxFanout {
  public:
    CxFanout(const Circuit&, Machine&);
    void add_rotation(Id wire, Angle angle, Id gate);
    void flush(Id wire);
    void emit(Id pivot, std::span<const Id> gates, std::span<const Id> controls,
              std::span<const Id> representatives);
    void emit_dirty(Id pivot, std::span<const Id> gates, Id source,
                    std::span<const std::pair<Id, Id>> tree_edges, std::span<const Id> representatives);

  private:
    struct Rotation {
        Angle angle = 0;
        Id gate = none;
    };
    struct Target {
        Id wire, gate;
        Angle half_angle;
    };
    const Circuit& circuit;
    Machine& machine;
    std::vector<Rotation> rotations;
    std::vector<Id> index;
    std::vector<Target> targets;
    void collect(Id pivot, std::span<const Id> gates);
};
} // namespace dqc::detail
