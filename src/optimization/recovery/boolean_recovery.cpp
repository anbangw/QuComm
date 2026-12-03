#include "dqc/routing/communication.hpp"
#include <algorithm>
#include <iterator>
#include <map>
#include <set>

namespace dqc {
namespace {
using Monomial = std::vector<Id>;
using Polynomial = std::set<Monomial>;
struct WorkLimit {};
struct Budget {
    size_t left = 2000000;
    void spend(size_t amount) {
        if (amount > left) {
            left = 0;
            throw WorkLimit{};
        }
        left -= amount;
    }
};
bool boolean_gate(Op op) {
    return op == Op::X || op == Op::CX || op == Op::MCX;
}
void toggle(Polynomial& p, Monomial term) {
    auto [it, inserted] = p.insert(std::move(term));
    if (!inserted)
        p.erase(it);
    if (p.size() > 4096)
        throw WorkLimit{};
}
class BooleanNetwork {
    // Sparse algebraic normal form over GF(2): XOR is addition, AND is
    // multiplication, and x*x=x. Every input, including a borrowed wire, is
    // an independent variable. No clean-ancilla assumption is made.
    std::map<Id, Polynomial> state;
    Budget& budget;

  public:
    explicit BooleanNetwork(Budget& work) : budget(work) {}
    const Polynomial& value(Id q) {
        auto [it, inserted] = state.try_emplace(q);
        if (inserted)
            it->second.insert({q});
        return it->second;
    }
    void apply(std::span<const Id> wires) {
        Polynomial product{Monomial{}};
        for (Id q : wires.first(wires.size() - 1)) {
            Polynomial next;
            for (const auto& a : product)
                for (const auto& b : value(q)) {
                    budget.spend(1 + a.size() + b.size());
                    Monomial term;
                    std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(term));
                    toggle(next, std::move(term));
                }
            product = std::move(next);
        }
        Id target = wires.back();
        value(target);
        auto& result = state.at(target);
        for (const auto& term : product) {
            budget.spend(1 + term.size());
            toggle(result, term);
        }
    }
    std::optional<Circuit> compact(Id width, size_t original_gates, std::uint64_t cx_count) {
        std::set<Id> changed;
        for (const auto& [q, polynomial] : state) {
            budget.spend(1);
            if (polynomial.size() != 1 || *polynomial.begin() != Monomial{q})
                changed.insert(q);
        }
        size_t gates = 0;
        for (Id q : changed) {
            const auto& polynomial = state.at(q);
            // Emit t ^= f(unchanged inputs). If one output still depends on
            // another changed output, retain the original reversible network.
            if (!polynomial.contains(Monomial{q}))
                return {};
            gates += polynomial.size() - 1;
            if (gates >= original_gates || cx_count >= none)
                return {};
            for (const auto& term : polynomial) {
                if (term == Monomial{q})
                    continue;
                budget.spend(1 + term.size());
                for (Id control : term)
                    if (changed.contains(control))
                        return {};
            }
        }
        Circuit result(width);
        for (Id q : changed)
            for (auto term : state.at(q)) {
                if (term == Monomial{q})
                    continue;
                auto op = term.empty() ? Op::X : term.size() == 1 ? Op::CX : Op::MCX;
                term.push_back(q);
                result.add(op, term);
                result.gates.back().cx_count = result.gates.size() == 1 ? Id(cx_count) : 0;
            }
        return result;
    }
};
} // namespace

std::optional<Circuit> recover_boolean_networks(const Circuit& c) {
    Circuit out(c.qubits);
    out.classical_bits = c.classical_bits;
    out.readout = c.readout;
    bool changed = false;
    Budget budget;
    auto append = [&](const Circuit& input, const Gate& g) {
        out.add(g.op, input.args(g), g.angle);
        out.gates.back().cx_count = g.cx_count;
    };
    for (size_t first = 0; first < c.gates.size();) {
        if (!budget.left || !boolean_gate(c.gates[first].op)) {
            append(c, c.gates[first++]);
            continue;
        }
        BooleanNetwork network(budget);
        std::vector<unsigned char> active(c.qubits), deferred(c.qubits);
        std::vector<Id> spectators;
        std::optional<Circuit> best;
        size_t best_end = first, count = 0;
        std::uint64_t cx_count = 0;
        auto compatible = [&](const Gate& g, const auto& seen) {
            auto w = c.args(g);
            for (Id i = 0; i < w.size(); ++i) {
                auto mode = unsigned(axis(g.op, i, g.count));
                if (seen[w[i]] && (mode == unsigned(Axis::Other) || seen[w[i]] != mode))
                    return false;
            }
            return true;
        };
        const size_t limit = first + std::min<size_t>(4096, c.gates.size() - first);
        try {
            for (size_t id = first; id < limit; ++id) {
                const auto& g = c.gates[id];
                bool boolean = boolean_gate(g.op);
                auto w = c.args(g);
                budget.spend(1 + w.size());
                if (g.op == Op::Barrier || !compatible(g, boolean ? deferred : active))
                    break;
                auto& seen = boolean ? active : deferred;
                for (Id i = 0; i < w.size(); ++i)
                    seen[w[i]] |= unsigned(axis(g.op, i, g.count));
                if (!boolean) {
                    spectators.push_back(Id(id));
                    continue;
                }
                network.apply(w);
                cx_count += g.cx_count;
                if (++count < 2)
                    continue;
                auto compact = network.compact(c.qubits, count, cx_count);
                if (compact) {
                    // These spectators commute with every Boolean operation
                    // in this prefix, so they can follow its exact replacement.
                    for (Id s : spectators) {
                        const auto& gate = c.gates[s];
                        compact->add(gate.op, c.args(gate), gate.angle);
                        compact->gates.back().cx_count = gate.cx_count;
                    }
                    best = std::move(compact);
                    best_end = id + 1;
                }
            }
        } catch (const WorkLimit&) {
            // Resource limits stop the search; they never truncate a polynomial.
            budget.left = 0;
        }
        if (best) {
            for (const auto& g : best->gates)
                append(*best, g);
            first = best_end;
            changed = true;
        } else
            append(c, c.gates[first++]);
    }
    return changed ? std::optional(std::move(out)) : std::nullopt;
}
} // namespace dqc
