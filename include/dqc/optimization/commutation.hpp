#pragma once
#include "dqc/hardware/hardware.hpp"
#include <optional>

namespace dqc {
// Pull legal commuting gates within a bounded window to reuse communication
// operands. A zero window disables the pass; unchanged order returns nullopt.
// The caller compares complete physical schedules before accepting this heuristic.
std::optional<Circuit> order_commuting_gates(const Circuit&, const Device&, const Mapping&, Id window = 64);
} // namespace dqc
