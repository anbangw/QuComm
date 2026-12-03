#include "dqc/optimization/commutation.hpp"
#include <numeric>
#include <tuple>

namespace dqc {
std::optional<Circuit> order_commuting_gates(const Circuit& c, const Device& d, const Mapping& map,
                                             Id window) {
    if (!window || c.gates.size() < 2)
        return std::nullopt;
    const Id size = Id(c.gates.size());
    std::vector<Id> next(size_t(size) + 1), order;
    std::iota(next.begin(), next.end(), 0);
    order.reserve(size);
    auto live = [&](Id id) {
        Id root = id;
        while (next[root] != root)
            root = next[root];
        while (id != root) {
            Id after = next[id];
            next[id] = root;
            id = after;
        }
        return root;
    };
    std::vector<double> costs(size);
    for (Id id = 0; id < size; ++id) {
        const auto& g = c.gates[id];
        if (g.op == Op::Barrier)
            continue;
        auto wires = c.args(g);
        Id target = map[wires.back()];
        for (Id q : wires.first(wires.size() - 1))
            costs[id] += d.dist(map[q], target);
    }
    std::vector<unsigned char> skipped(c.qubits), focus(c.qubits);
    std::vector<Id> touched, focused;
    bool changed = false;
    while (order.size() < size) {
        Id first = live(0), best = first;
        std::tuple<std::int64_t, double, Id> priority{1, 0, first};
        Id examined = 0;
        for (Id id = first; id < size && examined < window; id = live(id + 1), ++examined) {
            const auto& g = c.gates[id];
            auto wires = c.args(g);
            bool legal = true;
            std::int64_t reuse = 0;
            for (Id i = 0; i < wires.size(); ++i) {
                Id q = wires[i];
                auto mode = static_cast<unsigned char>(axis(g.op, i, g.count));
                if (skipped[q] && (mode == unsigned(Axis::Other) || skipped[q] != mode))
                    legal = false;
                if (costs[id] > 0 && focus[q] == mode && mode != unsigned(Axis::Other))
                    ++reuse;
            }
            auto rank = std::tuple{-reuse, costs[id], id};
            if (legal && rank < priority) {
                best = id;
                priority = rank;
            }
            // Every earlier live gate must commute with a pulled candidate,
            // including earlier candidates that were legal but not selected.
            for (Id i = 0; i < wires.size(); ++i) {
                Id q = wires[i];
                if (!skipped[q])
                    touched.push_back(q);
                skipped[q] |= static_cast<unsigned char>(axis(g.op, i, g.count));
            }
        }
        for (Id q : touched)
            skipped[q] = 0;
        touched.clear();
        changed |= best != order.size();
        order.push_back(best);
        next[best] = live(best + 1);

        const auto& chosen = c.gates[best];
        auto wires = c.args(chosen);
        if (costs[best] > 0) {
            for (Id q : focused)
                focus[q] = 0;
            focused.assign(wires.begin(), wires.end());
            for (Id i = 0; i < wires.size(); ++i)
                focus[wires[i]] = static_cast<unsigned char>(axis(chosen.op, i, chosen.count));
        } else {
            for (Id i = 0; i < wires.size(); ++i)
                if (focus[wires[i]] != unsigned(axis(chosen.op, i, chosen.count)))
                    focus[wires[i]] = 0;
        }
    }
    if (!changed)
        return std::nullopt;
    Circuit out(c.qubits);
    out.gates.reserve(c.gates.size());
    out.operands.reserve(c.operands.size());
    out.classical_bits = c.classical_bits;
    out.readout = c.readout;
    for (Id id : order) {
        const auto& g = c.gates[id];
        out.add(g.op, c.args(g), g.angle);
        out.gates.back().cx_count = g.cx_count;
    }
    return out;
}
} // namespace dqc
