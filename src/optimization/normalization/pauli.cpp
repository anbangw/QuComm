#include "dqc/core/ir.hpp"
#include <algorithm>

namespace dqc {
Circuit propagate_paulis(const Circuit& c) {
    Circuit out(c.qubits);
    out.gates.reserve(c.gates.size());
    std::vector<unsigned> frame(c.qubits);
    auto flush = [&](Id q) {
        if (frame[q])
            out.add(frame[q] == 1 ? Op::X : frame[q] == 2 ? Op::Z : Op::Y, {q});
        frame[q] = 0;
    };
    for (const auto& g : c.gates) {
        Op op = g.op;
        auto w = c.args(g);
        Id a = w[0];
        auto& p = frame[a];
        Angle t = g.angle;
        switch (op) {
        case Op::X:
            p ^= 1;
            continue;
        case Op::Y:
            p ^= 3;
            continue;
        case Op::Z:
            p ^= 2;
            continue;
        case Op::H:
            p = ((p & 1) << 1) | (p >> 1);
            break;
        case Op::CX:
            frame[w[1]] ^= p & 1;
            p ^= frame[w[1]] & 2;
            break;
        case Op::CZ:
            frame[w[1]] ^= (p & 1) << 1;
            p ^= (frame[w[1]] & 1) << 1;
            break;
        case Op::S:
        case Op::Sdg:
            p ^= (p & 1) << 1;
            break;
        case Op::T:
        case Op::Tdg:
            if (p & 1)
                op = op == Op::T ? Op::Tdg : Op::T;
            break;
        case Op::Rz:
            if (p & 1)
                t = -t;
            break;
        case Op::Rx:
            if (p & 2)
                t = -t;
            break;
        case Op::Ry:
            if (p == 1 || p == 2)
                t = -t;
            break;
        case Op::CP:
        case Op::CRz:
            for (Id q : w)
                if (frame[q] & 1)
                    flush(q);
            break;
        default:
            for (Id q : w)
                flush(q);
        }
        out.add(op, w, t);
        out.gates.back().cx_count = g.cx_count;
    }
    for (Id q = 0; q < c.qubits; ++q)
        flush(q);
    out.readout = c.readout;
    out.classical_bits = c.classical_bits;
    return out;
}
} // namespace dqc

namespace dqc {
Circuit normalize(const Circuit& c) {
    bool has_pauli = std::any_of(c.gates.begin(), c.gates.end(), [](const Gate& g) {
        return g.op == Op::X || g.op == Op::Y || g.op == Op::Z;
    });
    return has_pauli ? fold_phases(propagate_paulis(c)) : fold_phases(c);
}
} // namespace dqc
