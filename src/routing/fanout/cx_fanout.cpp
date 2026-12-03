#include "routing/fanout/cx_fanout.hpp"
#include "routing/fanout/dirty_fanout.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace dqc::detail {
CxFanout::CxFanout(const Circuit& c, Machine& m)
    : circuit(c), machine(m), rotations(c.qubits), index(c.qubits, none) {}

void CxFanout::add_rotation(Id wire, Angle angle, Id gate) {
    // Reduce large inputs before summing to preserve small rotations between them.
    rotations[wire].angle += angle_wrap(angle);
    rotations[wire].gate = gate;
}

void CxFanout::flush(Id wire) {
    auto& r = rotations[wire];
    if (r.angle != 0) {
        Id previous = machine.current_gate;
        machine.current_gate = r.gate;
        machine.local(Op::Rz, {machine.primary[wire]}, angle_wrap(r.angle));
        machine.current_gate = previous;
    }
    r = {};
}

void CxFanout::collect(Id pivot, std::span<const Id> gates) {
    targets.clear();
    for (Id id : gates) {
        const auto& g = circuit.gates[id];
        Id other = g.wire[0] == pivot ? g.wire[1] : g.wire[0];
        // CP(theta) contributes a half-angle on both wires and minus a
        // half-angle on their XOR. CRz omits the phase on its original control.
        Angle half = angle_wrap((g.op == Op::CZ ? angle_pi() : g.angle) / 2);
        if (g.op != Op::CRz)
            add_rotation(g.wire[0], half, id);
        add_rotation(g.wire[1], half, id);
        if (index[other] == none) {
            index[other] = Id(targets.size());
            targets.push_back({other, id, half});
        } else {
            targets[index[other]].half_angle += half;
        }
    }
    for (const auto& t : targets)
        index[t.wire] = none;
    std::erase_if(targets, [](const Target& t) { return t.half_angle == 0; });
}
void CxFanout::emit(Id pivot, std::span<const Id> gates, std::span<const Id> controls,
                    std::span<const Id> representatives) {
    collect(pivot, gates);
    const size_t count = targets.size(), lanes = controls.size();
    if (!count)
        return;

    // Conjugating a CX by a CNOT tree on its *targets* broadcasts X even
    // when every target is occupied or entangled. Choose how many targets
    // to drive directly; each doubling layer is a matching of local CXs.
    size_t seeds = count, depth = (count - 1) / lanes + 1;
    for (size_t s = count - 1; s > 0; --s) {
        size_t candidate = (s - 1) / lanes + 1 + 2 * std::bit_width((count - 1) / s);
        if (candidate < depth) {
            depth = candidate;
            seeds = s;
        }
    }
    auto layer = [&](size_t offset) {
        for (size_t i = 0; i < std::min(offset, count - offset); ++i) {
            const auto& child = targets[i + offset];
            machine.current_gate = child.gate;
            machine.local(Op::CX, {representatives[targets[i].wire], representatives[child.wire]});
        }
    };
    const size_t levels = std::bit_width((count - 1) / seeds);
    auto broadcast = [&] {
        for (size_t l = levels; l > 0; --l)
            layer(seeds << (l - 1));
        for (size_t i = 0; i < seeds; ++i) {
            machine.current_gate = targets[i].gate;
            machine.local(Op::CX, {controls[i % lanes], representatives[targets[i].wire]});
        }
        for (size_t l = 0; l < levels; ++l)
            layer(seeds << l);
    };
    broadcast();
    for (const auto& t : targets) {
        machine.current_gate = t.gate;
        machine.local(Op::Rz, {representatives[t.wire]}, angle_wrap(-t.half_angle));
    }
    broadcast();
}

void CxFanout::emit_dirty(Id pivot, std::span<const Id> gates, Id source,
                          std::span<const std::pair<Id, Id>> tree_edges,
                          std::span<const Id> representatives) {
    collect(pivot, gates);
    if (targets.empty())
        return;
    // Conjugate local rotations by a fanout on occupied data. Each target
    // temporarily holds y XOR x. A nonterminal relay may start in any state.
    std::vector<Id> physical;
    for (const auto& t : targets)
        physical.push_back(representatives[t.wire]);
    DirtyFanout fanout(machine, source, physical, tree_edges);
    machine.current_gate = gates.front();
    fanout.emit();
    for (const auto& t : targets) {
        machine.current_gate = t.gate;
        machine.local(Op::Rz, {representatives[t.wire]}, angle_wrap(-t.half_angle));
    }
    fanout.emit();
}
} // namespace dqc::detail
