#pragma once
#include "dqc/core/ir.hpp"

namespace dqc {
struct ApproximationOptions {
    bool enabled = false;
    double error_budget = 0;
};
struct ApproximationResult {
    Circuit circuit;
    std::uint64_t removed_rotations = 0, removed_controlled_rotations = 0;
    double error_bound = 0;
};
// Delete the smallest rotations within a single-kernel operator-norm budget.
// The bound accounts only for deletion of represented input rotations. It
// excludes angle rounding in other passes and does not imply arbitrary-precision
// floating-point execution or a bound on the entire compiler's numerical error.
// A zero budget removes only rotations whose angle is exactly zero.
ApproximationResult prune_small_rotations(const Circuit&, double error_budget);
} // namespace dqc
