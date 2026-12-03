#include "compiler/backend.hpp"
#include "routing/fanout/cx_fanout.hpp"
#include "dqc/routing/cat_distribution.hpp"
#include "dqc/routing/communication.hpp"
#include "routing/topology/mesh_tree.hpp"
#include "routing/phase/phase_cut.hpp"
#include "routing/phase/phase_meeting.hpp"
#include <algorithm>
#include <map>
#include <numeric>

namespace dqc {
namespace {
class FanoutRouter {
    const Circuit& c;
    Machine& m;
    std::vector<std::vector<Id>> at_node;
    std::vector<Id> terminals;
    std::vector<std::vector<PhaseCorrection>> pending;
    std::vector<Id> slots;
    std::vector<Id> representatives;
    std::optional<detail::CxFanout> cx;
    std::optional<CatDistribution> cats;
    bool fixed_data;
    using Key = std::pair<Id, std::vector<Id>>;
    std::map<Key, detail::MeshTree> plans;

    void execute(Id id, Id pivot, Id slot) {
        const Gate& g = c.gates[id];
        m.current_gate = id;
        m.local(g.op,
                {g.wire[0] == pivot ? slot : m.primary[g.wire[0]],
                 g.wire[1] == pivot ? slot : m.primary[g.wire[1]]},
                g.angle);
    }
    void flush(Id q) {
        for (auto outcome : pending[q])
            m.apply_phase(m.primary[q], outcome);
        pending[q].clear();
        if (cx)
            cx->flush(q);
    }
    void local_group(Id n, Id pivot, Id source) {
        const auto& ids = at_node[n];
        if (ids.empty())
            return;
        auto emit = [&](std::span<const Id> copies) {
            if (cx)
                cx->emit(pivot, ids, copies, representatives);
            else
                for (size_t i = 0; i < ids.size(); ++i)
                    execute(ids[i], pivot, copies[i % copies.size()]);
        };
        if (ids.size() < 6) {
            emit(std::span(&source, 1));
            return;
        }
        // Gates on distinct representatives of the same Z observable commute.
        // Copy only to clean local slots, then reverse every local CNOT.
        std::vector<Id> scratch;
        for (auto group : {&m.data[n], &m.buffers[n], &m.ports[n]})
            for (Id s : *group)
                if (m.status[s] == Slot::Empty && s != source)
                    scratch.push_back(s);
        size_t count = std::min({scratch.size(), size_t(7), (ids.size() - 1) / 4});
        std::partial_sort(scratch.begin(), scratch.begin() + count, scratch.end(), [&](Id a, Id b) {
            return std::pair{m.ready_at(a), a} < std::pair{m.ready_at(b), b};
        });
        scratch.resize(count);
        scratch.insert(scratch.begin(), source);
        for (size_t i = 1; i < scratch.size(); ++i) {
            m.set_status(scratch[i], Slot::Live);
            m.local(Op::CX, {scratch[(i - 1) / 2], scratch[i]});
        }
        emit(scratch);
        for (size_t i = scratch.size(); i-- > 1;) {
            m.local(Op::CX, {scratch[(i - 1) / 2], scratch[i]});
            m.set_status(scratch[i], Slot::Empty);
        }
    }
    void branch(const detail::MeshTree& tree, Id n, Id parent_slot, Id pivot) {
        // A saturated, single-interface relay cannot hold and forward a cat.
        // Serve any local consumers, release it, and branch from the last live ancestor.
        bool retain = !tree.children[n].empty() && m.free_count(n) >= 2;
        Id slot = parent_slot;
        if (retain || !at_node[n].empty()) {
            slot = tree.parent[n] == m.node[parent_slot] ? m.share_neighbor(parent_slot, n, pivot)
                                                         : m.share(parent_slot, n, pivot);
            local_group(n, pivot, slot);
            if (!retain)
                pending[pivot].push_back(m.measure_cat(slot));
        }
        for (Id child : tree.children[n])
            branch(tree, child, retain ? slot : parent_slot, pivot);
        if (retain)
            pending[pivot].push_back(m.measure_cat(slot));
    }
    bool can_forward(Id n) const {
        return m.free_count(n) >= 2 || (fixed_data && m.clean_data(n) != none);
    }
    Id extend(Id pivot, Id parent, Id n, bool forwarding) {
        Id slot = m.share_neighbor(parent, n, pivot);
        if (fixed_data && forwarding && m.spare_port(n) == none) {
            Id idle = m.clean_data(n);
            m.swap_local(slot, idle);
            slot = idle;
        }
        return slot;
    }
    void fixed_branch(const detail::MeshTree& tree, Id n, Id parent, Id pivot) {
        if (!tree.children[n].empty() && !can_forward(n)) {
            // The only interface would be occupied by the incoming Cat.
            // Compute all phase parities on the subtree and reverse the circuit.
            std::vector<std::pair<Id, Id>> edges{{m.node[parent], n}};
            std::vector<Id> ids;
            for (size_t i = 0; i < edges.size(); ++i) {
                Id node = edges[i].second;
                ids.insert(ids.end(), at_node[node].begin(), at_node[node].end());
                for (Id child : tree.children[node])
                    edges.emplace_back(node, child);
            }
            cx->emit_dirty(pivot, ids, parent, edges, representatives);
            return;
        }
        Id slot = extend(pivot, parent, n, !tree.children[n].empty());
        local_group(n, pivot, slot);
        for (Id child : tree.children[n])
            fixed_branch(tree, child, slot, pivot);
        pending[pivot].push_back(m.measure_cat(slot));
    }
    void packet(Id pivot, std::span<const Id> ids) {
        if (ids.empty())
            return;
        Id root = m.node[m.primary[pivot]];
        terminals.clear();
        for (Id id : ids) {
            const auto& w = c.gates[id].wire;
            Id n = m.node[representatives[w[w[0] == pivot ? 1 : 0]]];
            if (n != root && at_node[n].empty())
                terminals.push_back(n);
            at_node[n].push_back(id);
        }
        if (terminals.empty()) {
            local_group(root, pivot, m.primary[pivot]);
            at_node[root].clear();
            return;
        }
        m.current_gate = ids.front();
        if (cats && !cats->members(pivot).empty()) {
            if (cats->cover(pivot, terminals)) {
                ++m.metrics.blocks;
                local_group(root, pivot, m.primary[pivot]);
                at_node[root].clear();
                for (Id n : terminals) {
                    local_group(n, pivot, cats->at(pivot, n));
                    at_node[n].clear();
                }
                return;
            }
            // The remaining ports require the reversible dirty-relay schedule.
            cats->close(pivot);
            representatives[pivot] = m.primary[pivot];
        }
        std::sort(terminals.begin(), terminals.end());
        Key key{root, terminals};
        auto [entry, fresh] = plans.try_emplace(std::move(key));
        if (fresh)
            entry->second = detail::terminal_tree(m.device, root, terminals);
        const auto& tree = entry->second;
        ++m.metrics.blocks;
        slots[root] = m.primary[pivot];
        bool parallel = std::all_of(tree.order.begin() + 1, tree.order.end(),
                                    [&](Id n) { return tree.children[n].empty() || can_forward(n); });
        if (parallel) {
            for (Id n : std::span(tree.order).subspan(1))
                slots[n] = extend(pivot, slots[tree.parent[n]], n, !tree.children[n].empty());
            for (Id n : tree.order)
                local_group(n, pivot, slots[n]);
            // Any surviving GHZ member carries the same Z observable. Measure
            // each ancilla at its last use and place all corrections on the root.
            for (Id n : std::span(tree.order).subspan(1))
                pending[pivot].push_back(m.measure_cat(slots[n]));
        } else {
            local_group(root, pivot, m.primary[pivot]);
            for (Id child : tree.children[root]) {
                if (fixed_data)
                    fixed_branch(tree, child, m.primary[pivot], pivot);
                else
                    branch(tree, child, m.primary[pivot], pivot);
            }
        }
        at_node[root].clear();
        for (Id n : terminals)
            at_node[n].clear();
    }
    void unconstrained(std::span<const Id> ids) {
        std::vector<Id> degree(c.qubits);
        std::vector<std::vector<Id>> stars(c.qubits);
        for (Id i : ids)
            for (Id q : c.args(c.gates[i]))
                ++degree[q];
        for (Id i : ids) {
            auto [a, b] = c.gates[i].wire;
            Id pivot = degree[a] != degree[b] ? (degree[a] > degree[b] ? a : b) : std::min(a, b);
            stars[pivot].push_back(i);
        }
        for (Id q = 0; q < c.qubits; ++q)
            packet(q, stars[q]);
    }

  public:
    FanoutRouter(const Circuit& c, Machine& m, bool fixed = false)
        : c(c), m(m), at_node(m.device.size()), pending(c.qubits), slots(m.device.size()),
          representatives(m.primary), fixed_data(fixed) {}
    void run_cut(const detail::PhaseCut& cut, bool keep_members) {
        cx.emplace(c, m);
        if (keep_members)
            cats.emplace(m);
        for (auto [q, hub] : cut.visitors) {
            Id s = m.share_neighbor(m.primary[q], hub, q);
            if (m.spare_port(hub) == none) {
                Id park = m.clean_data(hub);
                m.swap_local(s, park);
                s = park;
            }
            representatives[q] = s;
            if (cats)
                cats->adopt_copy(q, s);
        }
        auto singles = [&](Id q, const std::vector<Id>& ids) {
            for (Id id : ids) {
                const auto& g = c.gates[id];
                m.current_gate = id;
                if (g.op == Op::Rz)
                    cx->add_rotation(q, g.angle, id);
                else
                    m.local(g.op, {m.primary[q]}, g.angle);
            }
        };
        for (Id i = 0; i < cut.rows.size(); ++i) {
            if (i == cut.boundary && !cats)
                for (auto [q, hub] : cut.visitors) {
                    pending[q].push_back(m.measure_cat(representatives[q]));
                    representatives[q] = m.primary[q];
                }
            const auto& row = cut.rows[i];
            Id q = row.wire;
            singles(q, row.before);
            if (i >= cut.boundary)
                packet(q, row.phases);
            m.current_gate = row.fence;
            if (cats && i >= cut.boundary) {
                cats->close(q);
                representatives[q] = m.primary[q];
            }
            flush(q);
            m.local(Op::H, {m.primary[q]});
            if (i < cut.boundary)
                packet(q, row.phases);
            singles(q, row.after);
        }
        for (Id q = 0; q < c.qubits; ++q)
            flush(q);
    }
    void run(PhaseFanout mode = PhaseFanout::Off, const detail::PhaseMeeting* meeting = nullptr) {
        m.adaptive_links = true;
        if (mode != PhaseFanout::Off)
            cx.emplace(c, m);
        const bool early = mode == PhaseFanout::Early;
        const Id n = Id(c.gates.size());
        // Scan towards the chosen anchor. A legal star sits after the last
        // preceding non-diagonal gate, or before the first subsequent one.
        std::vector<Id> fence(c.qubits, early ? 0 : n), head(n + 1, none), next(n);
        std::vector<Id> fences, batch;
        for (Id step = 0; step < n; ++step) {
            Id i = early ? step : n - 1 - step;
            const auto& g = c.gates[i];
            Id a = g.wire[0];
            if (g.count == 1 && axis(g.op, 0, 1) != Axis::Z) {
                fence[a] = early ? i + 1 : i;
                fences.push_back(i);
            } else if (!meeting || !meeting->moved[i]) {
                Id anchor = fence[a];
                if (g.count == 2) {
                    Id other = fence[g.wire[1]];
                    anchor = early ? std::max(anchor, other) : std::min(anchor, other);
                }
                next[i] = head[anchor];
                head[anchor] = i;
            }
        }
        auto bucket = [&](Id boundary, Id pivot) {
            batch.clear();
            for (Id i = head[boundary]; i != none; i = next[i]) {
                const auto& g = c.gates[i];
                if (g.count == 1) {
                    m.current_gate = i;
                    if (cx && g.op == Op::Rz)
                        cx->add_rotation(g.wire[0], g.angle, i);
                    else
                        m.local(g.op, {m.primary[g.wire[0]]}, g.angle);
                } else
                    batch.push_back(i);
            }
            if (early)
                std::reverse(batch.begin(), batch.end());
            if (pivot == none)
                unconstrained(batch);
            else
                packet(pivot, batch);
        };
        if (early)
            bucket(0, none);
        else
            std::reverse(fences.begin(), fences.end());
        for (Id stop : fences) {
            Id pivot = c.gates[stop].wire[0];
            if (!early)
                bucket(stop, pivot);
            m.current_gate = stop;
            flush(pivot);
            m.local(c.gates[stop].op, {m.primary[pivot]}, c.gates[stop].angle);
            if (early)
                bucket(stop + 1, pivot);
            if (meeting) {
                if (Id win = meeting->open_at[pivot]; win != none) {
                    const auto& window = meeting->windows[win];
                    for (Id q : window.visitors) {
                        Id slot = m.share_neighbor(m.primary[q], window.hub, q);
                        if (m.spare_port(window.hub) == none) {
                            if (Id idle = m.clean_data(window.hub); idle != none) {
                                m.swap_local(slot, idle);
                                slot = idle;
                            }
                        }
                        representatives[q] = slot;
                    }
                }
                packet(pivot, meeting->after[pivot]);
                if (Id win = meeting->close_at[pivot]; win != none)
                    for (Id q : meeting->windows[win].visitors) {
                        pending[q].push_back(m.measure_cat(representatives[q]));
                        representatives[q] = m.primary[q];
                    }
            }
        }
        if (!early)
            bucket(n, none);
        for (Id q = 0; q < c.qubits; ++q)
            flush(q);
    }
};
} // namespace
bool detail::only_diagonal_interactions(const Circuit& c) {
    return std::all_of(c.gates.begin(), c.gates.end(), [](const Gate& g) {
        return g.op != Op::Barrier && (g.count == 1 || (g.count == 2 && axis(g.op, 1, 2) == Axis::Z));
    });
}
bool route_diagonal_mesh(const Circuit& c, Machine& m) {
    if (!detail::only_diagonal_interactions(c))
        return false;
    FanoutRouter(c, m).run();
    return true;
}
static bool phase_stars(const Circuit& c, Machine& m, PhaseFanout mode, bool fixed) {
    if (!detail::only_diagonal_interactions(c))
        return false;
    if (mode == PhaseFanout::Meet) {
        auto meeting = detail::plan_phase_meetings(c, m);
        if (!meeting)
            return false;
        FanoutRouter(c, m, fixed).run(mode, &*meeting);
        return true;
    }
    if (mode != PhaseFanout::Early && mode != PhaseFanout::Late)
        return false;
    FanoutRouter(c, m, fixed).run(mode);
    return true;
}
bool route_phase_fanout(const Circuit& c, Machine& m, PhaseFanout mode) {
    return phase_stars(c, m, mode, false);
}
bool detail::route_cat_phase_stars(const Circuit& c, Machine& m, PhaseFanout mode) {
    if (mode == PhaseFanout::Cut || mode == PhaseFanout::Relay) {
        bool keep = mode == PhaseFanout::Relay;
        auto cut = detail::plan_phase_cut(c, m, keep);
        if (!cut)
            return false;
        FanoutRouter(c, m, true).run_cut(*cut, keep);
        return true;
    }
    return phase_stars(c, m, mode, true);
}
std::optional<std::uint64_t> dense_fanout_bound(const Circuit& c, const Device& d) {
    // For a complete interaction graph between two home partitions of sizes
    // a,b, any endpoint-fanout schedule must visit at least min(a,b) distinct
    // wire/destination pairs (a bipartite vertex cover). A tree edge can add
    // at most one such destination. Packing the largest capacities first
    // minimizes the sum over partition pairs, even after a buffer remap.
    const std::uint64_t n = c.qubits, pairs = n * (n - 1) / 2;
    if (pairs > c.gates.size())
        return std::nullopt;
    std::vector<std::uint64_t> seen((pairs + 63) / 64);
    std::uint64_t found = 0;
    for (const auto& g : c.gates) {
        if (g.count != 2)
            continue;
        auto [a, b] = std::minmax(g.wire[0], g.wire[1]);
        auto key = std::uint64_t(b) * (b - 1) / 2 + a;
        auto mask = std::uint64_t(1) << (key % 64);
        auto& word = seen[key / 64];
        found += !(word & mask);
        word |= mask;
    }
    if (found != pairs)
        return std::nullopt;
    auto cap = d.data;
    for (Id j = 0; j < d.size(); ++j)
        cap[j] -= d.buffers[j];
    std::sort(cap.begin(), cap.end(), std::greater<Id>());
    std::uint64_t left = n, bound = 0;
    for (Id i = 0; i < cap.size() && left; ++i) {
        auto used = std::min<std::uint64_t>(left, cap[i]);
        bound += i * used;
        left -= used;
    }
    return bound;
}
} // namespace dqc
