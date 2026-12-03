#include "compiler/backend.hpp"
#include "routing/fanout/dirty_fanout.hpp"
#include "dqc/routing/cat_distribution.hpp"
#include "routing/topology/mesh_tree.hpp"
#include <algorithm>
#include <numbers>

namespace dqc {
namespace {
enum class CatPaths { Ordinary, Lookahead, Bidirectional };
class CatRouter {
    const Circuit& c;
    Machine& m;
    CatDistribution cats;
    std::vector<Id> last, preferred, capacity, destinations, operands;
    CatPaths paths;
    std::vector<std::vector<Id>> uses;
    std::vector<size_t> cursor;
    std::vector<Id> future_sites;

    Id home_node(Id q) const {
        return m.node[m.primary[q]];
    }
    std::span<const Id> contact_sites(Id peer, bool diagonal) {
        destinations.assign(1, home_node(peer));
        if (diagonal)
            for (Id s : cats.members(peer))
                destinations.push_back(m.node[s]);
        return destinations;
    }
    Id attach(Id pivot, Id peer, bool diagonal) {
        if (paths != CatPaths::Ordinary) {
            future_sites.clear();
            const auto& timeline = uses[pivot];
            size_t first = cursor[pivot] + 1;
            for (size_t i = first; i < std::min(timeline.size(), first + 32); ++i) {
                const auto& next = c.gates[timeline[i]];
                auto wires = c.args(next);
                Id pos = Id(std::find(wires.begin(), wires.end(), pivot) - wires.begin());
                if (axis(next.op, pos, next.count) != Axis::Z)
                    break;
                for (Id q : wires)
                    if (q != pivot)
                        future_sites.push_back(home_node(q));
            }
            cats.prefer_nodes(future_sites);
        }
        return cats.extend_to_any(pivot, contact_sites(peer, diagonal), CatSpace::Reclaim, peer);
    }
    void borrowed_gate(const Gate& g) {
        cats.close_all();
        ++m.metrics.blocks;
        Id a = m.primary[g.wire[0]], b = m.primary[g.wire[1]];
        if (g.op == Op::CX) {
            detail::predicate_x(m, std::span(&a, 1), b);
            return;
        }
        Angle half = (g.op == Op::CZ ? angle_pi() : g.angle) / 2;
        if (g.op != Op::CRz)
            m.local(Op::Rz, {a}, half);
        m.local(Op::Rz, {b}, half);
        detail::predicate_x(m, std::span(&a, 1), b);
        m.local(Op::Rz, {b}, -half);
        detail::predicate_x(m, std::span(&a, 1), b);
    }
    bool saturated_broadcast(Id first, Id end) {
        Id pivot = c.gates[first].wire[0], root = home_node(pivot);
        std::vector<bool> odd(c.qubits), present(m.device.size());
        for (Id i = first; i < end; ++i) {
            Id q = c.gates[i].wire[1];
            odd[q] = !odd[q];
        }
        std::vector<Id> targets, terminals;
        for (Id q = 0; q < c.qubits; ++q)
            if (odd[q]) {
                targets.push_back(m.primary[q]);
                Id n = home_node(q);
                if (n != root && !present[n])
                    terminals.push_back(n);
                present[n] = true;
            }
        if (terminals.size() < 2)
            return false;
        auto tree = detail::terminal_tree(m.device, root, terminals);
        bool blocked = false;
        std::vector<std::pair<Id, Id>> edges;
        for (Id n : std::span(tree.order).subspan(1)) {
            // A single wave toggles every relay anchor. It is legal here
            // when that anchor is among the requested odd-parity targets.
            if (!present[n])
                return false;
            blocked |= capacity[n] < 2 && !tree.children[n].empty();
            edges.emplace_back(tree.parent[n], n);
        }
        if (!blocked)
            return false;
        cats.close_all();
        ++m.metrics.blocks;
        detail::DirtyFanout(m, m.primary[pivot], targets, edges).emit();
        return true;
    }
    void route_pair(Id id) {
        const auto& g = c.gates[id];
        auto [a, b] = g.wire;
        if (home_node(a) == home_node(b)) {
            m.local(g.op, {m.primary[a], m.primary[b]}, g.angle);
            return;
        }
        bool diagonal = g.op != Op::CX;
        Id pivot = preferred[id], peer = pivot == a ? b : a;
        if (diagonal && paths == CatPaths::Bidirectional &&
            (!cats.members(pivot).empty() || !cats.members(peer).empty())) {
            // A member occupying the last port can park locally and send, even
            // when it cannot receive with the other operand's slots pinned.
            auto price = [&](Id from, Id to) {
                return cats.distance_to_any(from, contact_sites(to, true), CatSpace::Reclaim, to);
            };
            Id forward = price(pivot, peer);
            if (forward != none && forward > 1 && price(peer, pivot) < forward) {
                std::swap(pivot, peer);
                redirected = true;
            }
        }
        auto before = m.metrics.epr();
        Id s = attach(pivot, peer, diagonal);
        if (s == none && diagonal) {
            std::swap(peer, pivot);
            s = attach(pivot, peer, true);
        }
        if (s == none) {
            borrowed_gate(g);
            return;
        }
        Id t = cats.at(peer, m.node[s]);
        cats.touch(s);
        cats.touch(t);
        m.metrics.blocks += m.metrics.epr() != before;
        m.local(g.op, {pivot == a ? s : t, pivot == b ? s : t}, g.angle);
    }

    bool cached_controls(std::span<const Id> wires) {
        Id host = home_node(wires.back()), missing = none;
        bool reused = false;
        operands.clear();
        for (Id q : wires) {
            Id slot = cats.at(q, host);
            if (slot == none) {
                if (missing != none)
                    return false;
                missing = Id(operands.size());
            }
            reused |= (slot != none && slot != m.primary[q]) || !cats.members(q).empty();
            operands.push_back(slot);
        }
        if (missing != none) {
            if (!reused)
                return false;
            // Other controls may be held on ports at the host. Preserve their slots.
            if (paths != CatPaths::Ordinary)
                cats.prefer_nodes({});
            Id slot = cats.extend(wires[missing], host, CatSpace::Preserve);
            if (slot == none)
                return false;
            operands[missing] = slot;
            ++m.metrics.blocks;
        }
        for (Id s : operands)
            cats.touch(s);
        m.local(Op::MCX, operands);
        return true;
    }

  public:
    bool redirected = false;
    CatRouter(const Circuit& circuit, Machine& machine, CatPaths paths = CatPaths::Ordinary)
        : c(circuit), m(machine), cats(m), last(c.qubits, none), preferred(c.gates.size()),
          capacity(m.device.size()), paths(paths), uses(paths == CatPaths::Ordinary ? 0 : c.qubits),
          cursor(uses.size()) {
        if (paths != CatPaths::Ordinary)
            for (Id i = 0; i < c.gates.size(); ++i)
                for (Id q : c.args(c.gates[i]))
                    uses[q].push_back(i);
        for (Id n = 0; n < m.device.size(); ++n)
            capacity[n] = m.free_count(n) + std::count_if(m.data[n].begin(), m.data[n].end(),
                                                          [&](Id s) { return m.status[s] == Slot::Empty; });
        std::vector<Id> next(c.qubits, none);
        for (size_t i = c.gates.size(); i-- > 0;) {
            const auto& g = c.gates[i];
            auto w = c.args(g);
            // For a diagonal gate either observable can travel. Prefer the
            // pivot whose next readable two-qubit interaction is closest in program order.
            if (w.size() == 2)
                preferred[i] = g.op != Op::CX && next[w[1]] < next[w[0]] ? w[1] : w[0];
            for (Id j = 0; j < w.size(); ++j) {
                Id q = w[j];
                if (last[q] == none)
                    last[q] = Id(i);
                if (axis(g.op, j, g.count) != Axis::Z)
                    next[q] = none;
                else if (g.count == 2)
                    next[q] = Id(i);
            }
        }
    }
    bool run() {
        m.expand_local_toffoli = true;
        bool narrow = std::find(capacity.begin(), capacity.end(), 1) != capacity.end();
        Id scanned = 0;
        for (Id id = 0; id < c.gates.size(); ++id) {
            m.current_gate = id;
            const auto& g = c.gates[id];
            if (narrow && id >= scanned && g.op == Op::CX) {
                scanned = id + 1;
                while (scanned < c.gates.size() && c.gates[scanned].op == Op::CX &&
                       c.gates[scanned].wire[0] == g.wire[0])
                    ++scanned;
                if (scanned - id > 1 && saturated_broadcast(id, scanned)) {
                    if (paths != CatPaths::Ordinary)
                        for (Id i = id; i < scanned; ++i)
                            for (Id q : c.args(c.gates[i]))
                                ++cursor[q];
                    id = scanned - 1;
                    continue;
                }
            }
            auto w = c.args(g);
            for (Id j = 0; j < w.size(); ++j)
                if (axis(g.op, j, g.count) != Axis::Z)
                    cats.close(w[j]);
            if (g.op == Op::Barrier || g.count == 1)
                physical_gate(c, id, m);
            else if (g.count == 2)
                route_pair(id);
            else if (!cached_controls(w)) {
                cats.close_all();
                if (!route_phase_tree(c, id, m))
                    return false;
            }
            for (Id q : w)
                if (last[q] == id)
                    cats.close(q);
            if (paths != CatPaths::Ordinary)
                for (Id q : w)
                    ++cursor[q];
        }
        return true;
    }
};
} // namespace

bool route_cat_tree(const Circuit& c, Machine& m, PhaseFanout order) {
    if (order != PhaseFanout::Off) {
        if (detail::route_cat_phase_stars(c, m, order))
            return true;
        // An arbitrary gate stream can request the same nearest-member
        // optimization even when it has no dense phase window.
        if (order != PhaseFanout::Relay)
            return false;
        if (detail::only_diagonal_interactions(c)) {
            bool forwarding = false;
            for (Id n = 0; n < m.device.size() && !forwarding; ++n)
                forwarding = m.free_count(n) >= 2 || m.clean_data(n) != none;
            if (!forwarding)
                return detail::route_cat_phase_stars(c, m, PhaseFanout::Early);
        }
    }
    auto trial = m.trial();
    if (!CatRouter(c, trial).run())
        return false;
    m.commit(std::move(trial));
    return true;
}

bool route_opportunistic_cat_tree(const Circuit& c, Machine& m, PhaseFanout order) {
    // The lookahead acts on the original gate order. Phase-star scheduling is
    // already evaluated separately by the compiler's ordinary Cat candidates.
    if (order != PhaseFanout::Off && order != PhaseFanout::Relay)
        return false;
    auto trial = m.trial();
    CatRouter router(c, trial, CatPaths::Bidirectional);
    bool feasible = router.run();
    if (router.redirected) {
        // A cheaper contact can leave a different tree for subsequent gates.
        // Compare both complete schedules, keeping the old one on an EPR tie.
        auto original = m.trial();
        if (CatRouter(c, original, CatPaths::Lookahead).run() &&
            (!feasible || original.metrics.epr() <= trial.metrics.epr())) {
            m.commit(std::move(original));
            return true;
        }
    }
    if (!feasible)
        return false;
    m.commit(std::move(trial));
    return true;
}
} // namespace dqc
