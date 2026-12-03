#include "dqc/core/ir.hpp"
#include <algorithm>
#include <numbers>

namespace dqc {
namespace {
void with_borrowed(Circuit& c, std::span<const Id> controls, Id t, std::span<const Id> spare) {
    if (controls.size() <= 2 || spare.size() >= controls.size() - 2) {
        dirty_mcx(c, controls, t, spare);
        return;
    }
    size_t p = (controls.size() + 1) / 2;
    auto a = controls.first(p), rest = controls.subspan(p);
    std::vector<Id> b(rest.begin(), rest.end()), tmp(rest.begin(), rest.end());
    b.push_back(spare.front());
    tmp.push_back(t);
    for (int i = 0; i < 2; ++i) {
        dirty_mcx(c, a, spare.front(), tmp);
        dirty_mcx(c, b, t, a);
    }
}
} // namespace
void lower_mcx(Circuit& c, std::span<const Id> ctrl, Id t) {
    std::vector<Id> spare;
    for (Id q = 0; q < c.qubits; ++q)
        if (q != t && std::find(ctrl.begin(), ctrl.end(), q) == ctrl.end())
            spare.push_back(q);
    if (!spare.empty() || ctrl.size() <= 2) {
        with_borrowed(c, ctrl, t, spare);
        return;
    }
    // Recursively take square roots of a phase gate; the true target can be
    // borrowed by each multi-controlled X because that subroutine restores it.
    c.add(Op::H, {t});
    Angle phi = angle_pi();
    while (ctrl.size() > 1) {
        Id last = ctrl.back();
        ctrl = ctrl.first(ctrl.size() - 1);
        phi /= 2;
        c.add(Op::CP, {last, t}, phi);
        with_borrowed(c, ctrl, last, std::span(&t, 1));
        c.add(Op::CP, {last, t}, -phi);
        with_borrowed(c, ctrl, last, std::span(&t, 1));
    }
    c.add(Op::CP, {ctrl.front(), t}, phi);
    c.add(Op::H, {t});
}
Circuit lower_controls(const Circuit& c) {
    Circuit result(c.qubits);
    result.gates.reserve(c.gates.size());
    for (auto& g : c.gates) {
        auto w = c.args(g);
        if (g.op == Op::MCX)
            lower_mcx(result, w.first(w.size() - 1), w.back());
        else
            result.add(g.op, w, g.angle);
    }
    result.classical_bits = c.classical_bits;
    result.readout = c.readout;
    return result;
}
} // namespace dqc
