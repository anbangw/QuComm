#include "dqc/core/ir.hpp"

#include <algorithm>
#include <cmath>

namespace dqc {
std::span<const Id> Circuit::args(const Gate& g) const {
    return {g.count <= 2 ? g.wire.data() : operands.data() + g.offset, g.count};
}
void Circuit::add(Op op, std::span<const Id> wires, Angle angle) {
    const size_t n = wires.size();
    Gate g{op, {wires[0], n > 1 ? wires[1] : none}, Id(n), Id(operands.size()), Id(op == Op::CX), angle};
    if (n > 2)
        operands.insert(operands.end(), wires.begin(), wires.end());
    gates.push_back(g);
}
std::string_view name(Op op) {
    static constexpr std::string_view names[]{"h",  "x",  "y",  "z",  "s",   "sdg", "t",   "tdg",    "rx",
                                              "ry", "rz", "cx", "cz", "crz", "cp",  "mcx", "barrier"};
    return names[unsigned(op)];
}
Axis axis(Op op, Id i, Id n) {
    switch (op) {
    case Op::X:
    case Op::Rx:
        return Axis::X;
    case Op::CX:
    case Op::MCX:
        return i + 1 == n ? Axis::X : Axis::Z;
    case Op::H:
    case Op::Y:
    case Op::Ry:
    case Op::Barrier:
        return Axis::Other;
    default:
        return Axis::Z;
    }
}
bool commutes(const Circuit& c, const Gate& a, const Gate& b) {
    auto x = c.args(a), y = c.args(b);
    for (Id i = 0; i < x.size(); ++i)
        for (Id j = 0; j < y.size(); ++j)
            if (x[i] == y[j]) {
                auto ax = axis(a.op, i, a.count);
                if (ax == Axis::Other || ax != axis(b.op, j, b.count))
                    return false;
            }
    return true;
}
// CX Rz(t) CX = CRz(-2t) Rz(t). Preserve any residual target rotation.
Circuit fold_phases(const Circuit& c) {
    Circuit out(c.qubits);
    out.gates.reserve(c.gates.size());
    for (size_t i = 0; i < c.gates.size(); ++i) {
        const Gate& g = c.gates[i];
        if (g.op == Op::CX && i + 2 < c.gates.size()) {
            const auto& r = c.gates[i + 1];
            const auto& end = c.gates[i + 2];
            if (r.op == Op::Rz && r.wire[0] == g.wire[1] && end.op == Op::CX && end.wire == g.wire) {
                out.add(Op::CRz, c.args(g), -2 * r.angle);
                out.gates.back().cx_count = g.cx_count + end.cx_count;
                Angle residual = r.angle;
                i += 2;
                if (i + 1 < c.gates.size() && c.gates[i + 1].op == Op::Rz &&
                    c.gates[i + 1].wire[0] == g.wire[1])
                    residual += c.gates[++i].angle;
                if (residual != 0.0)
                    out.add(Op::Rz, {g.wire[1]}, residual);
                continue;
            }
        }
        out.add(g.op, c.args(g), g.angle);
        out.gates.back().cx_count = g.cx_count;
    }
    out.classical_bits = c.classical_bits;
    out.readout = c.readout;
    return out;
}
void toffoli(Circuit& c, Id a, Id b, Id t) {
    c.add(Op::H, {t});
    c.add(Op::CX, {b, t});
    c.add(Op::Tdg, {t});
    c.add(Op::CX, {a, t});
    c.add(Op::T, {t});
    c.add(Op::CX, {b, t});
    c.add(Op::Tdg, {t});
    c.add(Op::CX, {a, t});
    c.add(Op::T, {b});
    c.add(Op::T, {t});
    c.add(Op::H, {t});
    c.add(Op::CX, {a, b});
    c.add(Op::Tdg, {b});
    c.add(Op::CX, {a, b});
    c.add(Op::T, {a});
}
// Four traversals of a borrowed-bit ladder. Every borrowed wire is restored,
// including when it starts entangled with the input or the environment.
void dirty_mcx(Circuit& c, std::span<const Id> v, Id t, std::span<const Id> tmp) {
    if (v.empty()) {
        c.add(Op::X, {t});
        return;
    }
    if (v.size() == 1) {
        c.add(Op::CX, {v[0], t});
        return;
    }
    if (v.size() == 2) {
        toffoli(c, v[0], v[1], t);
        return;
    }
    auto rung = [&](size_t i) {
        Id target = i + 1 == v.size() ? t : tmp[i - 1];
        toffoli(c, i == 1 ? v[0] : tmp[i - 2], v[i], target);
    };
    for (size_t i = v.size() - 1; i > 1; --i)
        rung(i);
    rung(1);
    for (size_t i = 2; i < v.size(); ++i)
        rung(i);
    for (size_t i = v.size() - 2; i > 1; --i)
        rung(i);
    rung(1);
    for (size_t i = 2; i + 1 < v.size(); ++i)
        rung(i);
}
} // namespace dqc
