#include "dqc/optimization/approximation.hpp"
#include <algorithm>
#include <cmath>

namespace dqc {
namespace {
struct Candidate {
    Id gate;
    Angle cost;
};
double round_up(Angle value) {
    double rounded = static_cast<double>(value);
    if (static_cast<Angle>(rounded) < value)
        rounded = std::nextafter(rounded, std::numeric_limits<double>::infinity());
    return rounded;
}
} // namespace

ApproximationResult prune_small_rotations(const Circuit& c, double error_budget) {
    std::vector<Candidate> candidates;
    candidates.reserve(c.gates.size());
    for (Id id = 0; id < c.gates.size(); ++id) {
        const auto& gate = c.gates[id];
        if (gate.op != Op::CP && gate.op != Op::CRz && gate.op != Op::Rx && gate.op != Op::Ry &&
            gate.op != Op::Rz)
            continue;
        const Angle angle = angle_abs(gate.angle);
        Angle cost = angle;
        if (gate.op != Op::CP) {
            cost /= 2;
            // A nonzero subnormal angle must never cost zero.
            if (cost * 2 < angle)
                cost = angle_next_up(cost);
        }
        // ||CP(theta)-I|| <= |theta|, and the other rotations have eigenphases
        // +/-theta/2. Any pair of unitaries is at most two apart in this norm.
        candidates.push_back({id, std::min(Angle(2), cost)});
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate& a, const Candidate& b) { return a.cost < b.cost; });
    std::vector<bool> removed(c.gates.size());
    ApproximationResult result{Circuit(c.qubits)};
    Angle total = 0;
    for (const auto& candidate : candidates) {
        Angle next = total;
        if (candidate.cost != 0)
            next = angle_next_up(total + candidate.cost);
        double reported = round_up(next);
        if (reported > error_budget)
            break;
        total = next;
        result.error_bound = reported;
        removed[candidate.gate] = true;
        ++result.removed_rotations;
        const auto op = c.gates[candidate.gate].op;
        result.removed_controlled_rotations += op == Op::CP || op == Op::CRz;
    }
    auto& out = result.circuit;
    out.gates.reserve(c.gates.size() - result.removed_rotations);
    out.operands.reserve(c.operands.size());
    out.classical_bits = c.classical_bits;
    out.readout = c.readout;
    for (Id id = 0; id < c.gates.size(); ++id) {
        if (removed[id])
            continue;
        const auto& gate = c.gates[id];
        out.add(gate.op, c.args(gate), gate.angle);
        out.gates.back().cx_count = gate.cx_count;
    }
    return result;
}
} // namespace dqc
