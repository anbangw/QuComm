#include "dqc/routing/communication.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace dqc {
std::optional<Circuit> recover_cx_fanouts(const Circuit& c) {
    // Recognize local CX ... Rz ... CX conjugations inside arbitrary input.
    // Gates on the control must be Z-compatible; other target operations and
    // barriers fence the match. Independent gates keep their original order.
    std::vector<std::vector<Id>> uses(c.qubits), writes(c.qubits);
    std::vector<Id> barriers;
    for (Id id = 0; id < c.gates.size(); ++id) {
        const auto& g = c.gates[id];
        auto w = c.args(g);
        if (g.op == Op::Barrier)
            barriers.push_back(id);
        for (Id i = 0; i < w.size(); ++i) {
            uses[w[i]].push_back(id);
            if (axis(g.op, i, g.count) != Axis::Z)
                writes[w[i]].push_back(id);
        }
    }
    std::vector<bool> removed(c.gates.size());
    std::vector<Id> control(c.gates.size(), none), cx_count(c.gates.size());
    // A recovered CRz reads an additional control not present in the original
    // Rz. Later matches must see that new dependency when they use it as target.
    std::vector<std::set<Id>> added_uses(c.qubits);
    std::vector<Id> rotations;
    bool changed = false;
    auto intervenes = [&](const std::vector<Id>& ids, Id first, Id last) {
        for (auto it = std::upper_bound(ids.begin(), ids.end(), first); it != ids.end() && *it < last; ++it)
            if (!removed[*it])
                return true;
        return false;
    };
    for (Id first = 0; first < c.gates.size(); ++first) {
        const auto& g = c.gates[first];
        if (removed[first] || g.op != Op::CX)
            continue;
        auto [a, b] = g.wire;
        rotations.clear();
        Id last = none;
        const auto& timeline = uses[b];
        for (auto it = std::upper_bound(timeline.begin(), timeline.end(), first); it != timeline.end();
             ++it) {
            Id id = *it;
            if (removed[id])
                continue;
            const auto& next = c.gates[id];
            if (next.op == Op::Rz && control[id] == none && angle_isfinite(-2 * next.angle)) {
                rotations.push_back(id);
                continue;
            }
            if (next.op == Op::CX && next.wire == g.wire)
                last = id;
            break;
        }
        if (last == none || intervenes(barriers, first, last) || intervenes(writes[a], first, last))
            continue;
        auto extra = added_uses[b].upper_bound(first);
        if (extra != added_uses[b].end() && *extra < last)
            continue;
        auto count = std::uint64_t(g.cx_count) + c.gates[last].cx_count;
        if (count >= none)
            continue;
        removed[first] = removed[last] = changed = true;
        for (Id id : rotations) {
            control[id] = a;
            added_uses[a].insert(id);
        }
        if (!rotations.empty())
            cx_count[rotations.front()] = Id(count);
    }
    if (!changed)
        return std::nullopt;
    Circuit out(c.qubits);
    out.classical_bits = c.classical_bits;
    out.readout = c.readout;
    for (Id id = 0; id < c.gates.size(); ++id) {
        if (removed[id])
            continue;
        const auto& g = c.gates[id];
        if (control[id] != none) {
            out.add(Op::CRz, {control[id], g.wire[0]}, -2 * g.angle);
            out.gates.back().cx_count = cx_count[id];
        }
        out.add(g.op, c.args(g), g.angle);
        out.gates.back().cx_count = g.cx_count;
    }
    return out;
}
} // namespace dqc
