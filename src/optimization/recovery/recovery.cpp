#include "dqc/routing/communication.hpp"
#include <algorithm>

namespace dqc {
std::optional<Circuit> recover_toffolis(const Circuit& c) {
    static const Circuit pattern = [] {
        Circuit gates(3);
        toffoli(gates, 0, 1, 2);
        return gates;
    }();
    std::optional<Circuit> out;
    auto append = [&](const Gate& g) {
        out->add(g.op, c.args(g), g.angle);
        out->gates.back().cx_count = g.cx_count;
    };
    for (size_t i = 0; i < c.gates.size();) {
        const auto& first = c.gates[i];
        const size_t limit = i + std::min<size_t>(256, c.gates.size() - i);
        if (first.op == Op::H && c.gates.size() - i >= pattern.gates.size()) {
            // Identify the two controls from the target's dependency chain;
            // unrelated gates need not be adjacent to the decomposition.
            std::vector<Id> target_uses;
            for (size_t j = i + 1; j < limit && target_uses.size() < 3; ++j) {
                const auto& g = c.gates[j];
                if (g.op == Op::Barrier)
                    break;
                auto w = c.args(g);
                if (std::find(w.begin(), w.end(), first.wire[0]) != w.end())
                    target_uses.push_back(Id(j));
            }
            if (target_uses.size() == 3) {
                const auto& b = c.gates[target_uses[0]];
                const auto& phase = c.gates[target_uses[1]];
                const auto& a = c.gates[target_uses[2]];
                std::array<Id, 3> q{a.wire[0], b.wire[0], first.wire[0]};
                bool match = a.op == Op::CX && b.op == Op::CX && phase.op == Op::Tdg && a.wire[1] == q[2] &&
                             b.wire[1] == q[2] && q[0] != q[1] && q[1] != q[2] && q[0] != q[2];
                Circuit mapped(c.qubits);
                if (match)
                    for (const auto& g : pattern.gates) {
                        std::array<Id, 2> w{q[g.wire[0]], g.count == 2 ? q[g.wire[1]] : none};
                        mapped.add(g.op, std::span(w).first(g.count), g.angle);
                    }
                std::vector<bool> used(mapped.gates.size());
                std::vector<Id> spectators;
                size_t end = i, matched = 0;
                std::uint64_t count = 0;
                for (; match && end < limit && matched < mapped.gates.size(); ++end) {
                    const auto& got = c.gates[end];
                    if (got.op == Op::Barrier) {
                        match = false;
                        break;
                    }
                    Id found = none;
                    for (Id j = 0; j < mapped.gates.size(); ++j) {
                        const auto& want = mapped.gates[j];
                        if (used[j] || want.op != got.op || want.count != got.count ||
                            !std::equal(mapped.args(want).begin(), mapped.args(want).end(),
                                        c.args(got).begin()))
                            continue;
                        bool ready = true;
                        for (Id k = 0; k < j && ready; ++k)
                            ready = used[k] || commutes(mapped, mapped.gates[k], want);
                        if (ready) {
                            found = j;
                            break;
                        }
                    }
                    if (found != none) {
                        used[found] = true;
                        ++matched;
                        count += got.cx_count;
                    } else {
                        // Moving a spectator after the replacement may cross
                        // only still-unmatched gates that commute with it.
                        for (Id j = 0; j < mapped.gates.size() && match; ++j)
                            match = used[j] || commutes(c, got, mapped.gates[j]);
                        if (match)
                            spectators.push_back(Id(end));
                    }
                }
                if (match && matched == mapped.gates.size() && count < none) {
                    if (!out) {
                        out.emplace(c.qubits);
                        out->classical_bits = c.classical_bits;
                        out->readout = c.readout;
                        for (size_t j = 0; j < i; ++j)
                            append(c.gates[j]);
                    }
                    out->add(Op::MCX, q);
                    out->gates.back().cx_count = Id(count);
                    for (Id id : spectators)
                        append(c.gates[id]);
                    i = end;
                    continue;
                }
            }
        }
        if (out)
            append(first);
        ++i;
    }
    return out;
}
} // namespace dqc
