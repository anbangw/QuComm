#include "dqc/routing/cat_distribution.hpp"
#include "dqc/routing/communication.hpp"
#include <algorithm>
#include <cmath>

namespace dqc {
namespace {
struct Replica {
    Id slot, parent;
};
struct Product {
    std::vector<Id> controls, physical;
    Id slot;
};
struct Visit {
    Id q = none, host = none;
    double score = std::numeric_limits<double>::infinity();
    bool move = false;
};

// Keep a writable wire at its last point of use. Read-only operands may have
// coherent representatives in the Z or X basis, including the target of MCX.
class VisitRouter {
    const Circuit& c;
    Machine& m;
    const MeshPolicy& policy;
    bool restore;
    std::vector<std::vector<Id>> uses;
    std::vector<size_t> cursor;
    std::vector<std::vector<Replica>> copies;
    std::optional<CatDistribution> cats;
    std::vector<Axis> basis;
    std::vector<Id> operands;
    std::vector<Product> products;
    std::vector<unsigned char> done;
    std::vector<Id> path_hints;
    Id here(Id q) const {
        return m.node[m.primary[q]];
    }
    Id replica(Id q, Id n) const {
        if (cats)
            return cats->at(q, n);
        if (here(q) == n)
            return m.primary[q];
        for (auto edge : copies[q])
            if (m.node[edge.slot] == n)
                return edge.slot;
        return none;
    }
    bool park_primary(Id q) {
        Id slot = m.primary[q], n = m.node[slot];
        if (std::find(m.ports[n].begin(), m.ports[n].end(), slot) == m.ports[n].end())
            return false;
        Id place = m.storage(n);
        if (place == none)
            place = m.clean_data(n);
        if (place == none)
            return false;
        m.swap_local(slot, place);
        m.primary[q] = place;
        for (auto& product : products)
            for (Id& control : product.physical)
                if (control == slot)
                    control = place;
        return true;
    }
    void release(Id q, Id host = none) {
        if (basis[q] == Axis::Other)
            return;
        if (cats) {
            if (host == none)
                cats->close(q);
            else cats->localize(q, host);
        } else {
            for (auto i = copies[q].rbegin(); i != copies[q].rend(); ++i)
                m.unshare(i->parent, i->slot);
            copies[q].clear();
        }
        if (basis[q] == Axis::X)
            m.local(Op::H, {m.primary[q]});
        basis[q] = Axis::Other;
        if (host != none && policy.opportunistic && policy.reuse_transfers && m.spare_port(host) == none)
            park_primary(q);
    }
    // A basis change requires a single writable state, but it need not be
    // decoded at the old primary. Choose an already paid-for representative
    // near the next interaction. Keep a usable interface for later departures.
    Id writable_site(Id q, Id id) const {
        Id best = here(q);
        if (!policy.opportunistic || !policy.reuse_transfers || cats->members(q).empty())
            return best;
        std::span<const Id> peers;
        size_t scanned = 0;
        for (size_t i = cursor[q]; i < uses[q].size() && scanned <= policy.lookahead; ++i) {
            Id next = uses[q][i];
            if (done[next] || next < id)
                continue;
            const auto& gate = c.gates[next];
            if (gate.op == Op::Barrier)
                break;
            ++scanned;
            if (gate.count > 1) {
                peers = c.args(gate);
                break;
            }
        }
        if (peers.empty())
            return best;
        auto cost = [&](Id n) {
            double sum = 0;
            for (Id peer : peers)
                if (peer != q)
                    sum += m.transfer_price(n, here(peer));
            return sum;
        };
        double price = cost(best);
        for (Id slot : cats->members(q)) {
            Id n = m.node[slot];
            bool on_port = std::find(m.ports[n].begin(), m.ports[n].end(), slot) != m.ports[n].end();
            if (on_port && m.spare_port(n) == none && m.storage(n) == none && m.clean_data(n) == none)
                continue;
            double candidate = cost(n);
            if (candidate < price) {
                best = n;
                price = candidate;
            }
        }
        return best;
    }
    void retire_product(size_t i) {
        m.unshare_product(products[i].physical, products[i].slot);
        if (i + 1 != products.size())
            products[i] = std::move(products.back());
        products.pop_back();
    }
    void invalidate(Id q) {
        for (size_t i = products.size(); i-- > 0;)
            if (std::binary_search(products[i].controls.begin(), products[i].controls.end(), q))
                retire_product(i);
    }
    void release_all() {
        while (!products.empty())
            retire_product(products.size() - 1);
        for (Id q = 0; q < c.qubits; ++q)
            release(q);
    }
    bool landing_available(Id q, Id host) const {
        return m.free_count(host) >= 2 || (m.idle_data && m.clean_data(host) != none) ||
               (m.node[m.home[q]] == host && m.status[m.home[q]] == Slot::Empty);
    }
    void clear_interfaces(Id a, Id b, Id migrant = none) {
        if (a == b)
            return;
        if (!policy.opportunistic) {
            for (Id n = a;; n = m.device.step(n, b)) {
                if (m.spare_port(n) == none) {
                    release_all();
                    return;
                }
                if (n == b)
                    return;
            }
        }
        auto needs_landing = [&] { return migrant != none && !landing_available(migrant, b); };
        if (m.can_prepare(a, b) && !needs_landing())
            return;
        for (Id n : m.transfer_path(a, b)) {
            // A lazy migrant may occupy an optical interface even though
            // a local data vacancy is available. Parking costs no EPR.
            if (m.spare_port(n) == none)
                for (Id q = 0; q < c.qubits; ++q) {
                    if (here(q) == n && park_primary(q))
                        break;
                }
            auto blocked = [&] {
                return m.spare_port(n) == none || (n != a && n != b && !m.can_relay(n)) ||
                       (n == b && needs_landing());
            };
            // Evict only state on the blocked path. Unrelated families
            // remain useful, and measuring one Cat member leaves its other
            // members coherent with a deferred phase correction.
            for (size_t i = products.size(); i-- > 0 && blocked();)
                if (m.node[products[i].slot] == n)
                    retire_product(i);
            for (Id q = 0; q < c.qubits && blocked(); ++q)
                cats->retire(q, n);
        }
    }
    Id source(Id q, Id dst) const {
        Id s = m.primary[q];
        auto price = [&](Id node) {
            return policy.opportunistic ? m.transfer_price(node, dst) : m.device.dist(node, dst);
        };
        auto consider = [&](Id slot) {
            Id n = m.node[slot];
            if (m.spare_port(n) != none && price(n) < price(m.node[s]))
                s = slot;
        };
        if (cats) {
            for (Id slot : cats->members(q))
                consider(slot);
        } else
            for (auto r : copies[q])
                consider(r.slot);
        return s;
    }
    void start_basis(Id q, Axis mode) {
        if (basis[q] == Axis::Other) {
            basis[q] = mode;
            if (mode == Axis::X)
                m.local(Op::H, {m.primary[q]});
        }
    }
    Id copy(Id q, Axis mode, Id host) {
        if (auto s = replica(q, host); s != none)
            return s;
        if (cats) {
            start_basis(q, mode);
            if (policy.opportunistic) {
                path_hints.clear();
                size_t count = 0;
                for (size_t i = cursor[q]; i < uses[q].size() && count < policy.lookahead; ++i) {
                    Id id = uses[q][i];
                    if (done[id] || id <= m.current_gate)
                        continue;
                    const auto& gate = c.gates[id];
                    auto wires = c.args(gate);
                    Id pos = Id(std::find(wires.begin(), wires.end(), q) - wires.begin());
                    if (gate.op == Op::Barrier || axis(gate.op, pos, gate.count) != mode)
                        break;
                    ++count;
                    for (Id other : wires)
                        if (other != q)
                            path_hints.push_back(here(other));
                }
                cats->prefer_nodes(path_hints);
            }
            if (Id slot = cats->extend(q, host); slot != none) {
                ++m.metrics.blocks;
                return slot;
            }
        }
        Id parent = source(q, host);
        clear_interfaces(m.node[parent], host);
        parent = source(q, host);
        start_basis(q, mode);
        Id s = m.share(parent, host, q);
        ++m.metrics.blocks;
        if (cats)
            cats->adopt_copy(q, s);
        else
            copies[q].push_back({s, parent});
        return s;
    }
    // Score one visit in EPR-link units per useful interaction. A change of
    // basis fences a cat epoch. For a migration, charge the marginal distance
    // to the next distinct partner, including restoration when requested.
    void candidate(Visit& best, Id q, Id host, Axis mode) {
        const auto& d = m.device;
        auto onward = [&](Id node) {
            return policy.opportunistic ? m.transfer_price(host, node) - m.transfer_price(here(q), node)
                                        : d.dist(host, node) - d.dist(here(q), node);
        };
        const Id start = here(q);
        const double distance = m.transfer_price(start, host);
        Id hits = 1, epochs = 1;
        double onward_cost = 0;
        Axis last = mode;
        bool broken = false;
        const size_t begin = cursor[q] + 1, limit = std::min(uses[q].size(), begin + policy.lookahead);
        size_t k = begin;
        for (; k < limit; ++k) {
            if (policy.opportunistic && done[uses[q][k]])
                continue;
            auto& g = c.gates[uses[q][k]];
            if (g.op == Op::Barrier)
                break;
            auto ws = c.args(g);
            Id peer = none, pos = 0;
            for (Id i = 0; i < ws.size(); ++i) {
                if (ws[i] == q)
                    pos = i;
                else if (peer == none)
                    peer = here(ws[i]);
                else if (peer != here(ws[i])) {
                    peer = d.size();
                    break;
                }
            }
            if (peer == d.size()) {
                for (Id r : ws)
                    if (r != q)
                        onward_cost += onward(here(r));
                onward_cost /= ws.size() - 1;
                break;
            }
            Axis use = axis(g.op, pos, g.count);
            if (peer == none) {
                broken |= use != last;
                continue;
            }
            if (peer != host) {
                onward_cost = onward(peer);
                break;
            }
            ++hits;
            epochs += broken || last != use;
            broken = false;
            last = use;
        }
        if (k == uses[q].size() && restore) {
            Id home = m.node[m.home[q]];
            onward_cost = onward(home);
        }
        double first = 0;
        if (replica(q, host) == none) {
            Id hops = cats ? cats->distance(q, host) : none;
            first = hops != none ? hops : m.transfer_price(m.node[source(q, host)], host);
        }
        double score = (first + (epochs - 1) * distance) / hits;
        if (score < best.score)
            best = {q, host, score, false};
        if (!landing_available(q, host))
            return;
        double migration = std::max(0., distance + policy.return_weight * onward_cost) / hits;
        // Keep a single-basis cat on an exact tie. It leaves the primary at home.
        if (migration < best.score)
            best = {q, host, migration, true};
    }
    void execute(const Gate& g, std::span<const Id> w, Id visitor = none, Id slot = none) {
        operands.clear();
        for (Id q : w) {
            Id s = q == visitor ? slot : m.primary[q];
            operands.push_back(s);
            if (basis[q] == Axis::X)
                m.local(Op::H, {s});
        }
        m.local(g.op, operands, g.angle);
        for (size_t i = 0; i < w.size(); ++i)
            if (basis[w[i]] == Axis::X)
                m.local(Op::H, {operands[i]});
    }
    void completed(Id id) {
        done[id] = true;
        for (Id q : c.args(c.gates[id])) {
            while (cursor[q] < uses[q].size() && done[uses[q][cursor[q]]])
                ++cursor[q];
            if (cursor[q] == uses[q].size())
                release(q);
        }
    }
    bool legal_before(Id id, Id first) const {
        if (c.gates[id].op == Op::Barrier)
            return false;
        for (Id previous = first; previous < id; ++previous)
            if (!done[previous] &&
                (c.gates[previous].op == Op::Barrier || !commutes(c, c.gates[previous], c.gates[id])))
                return false;
        return true;
    }
    // Consume a gate at an existing intersection of live families. This can
    // use a relay member even when neither primary resides at that node.
    bool resident_gate(Id id, bool emit) {
        const auto& g = c.gates[id];
        if (g.op == Op::Barrier)
            return false;
        auto wires = c.args(g);
        for (Id i = 0; i < wires.size(); ++i)
            if (basis[wires[i]] != Axis::Other && basis[wires[i]] != axis(g.op, i, g.count))
                return false;
        auto at_node = [&](Id node) {
            for (Id q : wires)
                if (replica(q, node) == none)
                    return false;
            if (!emit)
                return true;
            operands.clear();
            for (Id i = 0; i < wires.size(); ++i) {
                Id q = wires[i], slot = replica(q, node);
                if (axis(g.op, i, g.count) != Axis::Z)
                    invalidate(q);
                operands.push_back(slot);
                if (basis[q] == Axis::X)
                    m.local(Op::H, {slot});
            }
            m.local(g.op, operands, g.angle);
            for (Id i = 0; i < wires.size(); ++i)
                if (basis[wires[i]] == Axis::X)
                    m.local(Op::H, {operands[i]});
            return true;
        };
        if (at_node(here(wires.front())))
            return true;
        for (Id slot : cats->members(wires.front()))
            if (at_node(m.node[slot]))
                return true;
        return false;
    }
    // Pull only already resident, commuting work. The physical route creates
    // the opportunity; no extra communication is issued to manufacture one.
    void consume_resident(Id first) {
        const Id end = Id(std::min<size_t>(c.gates.size(), size_t(first) + policy.lookahead + 1));
        for (Id id = first + 1; id < end; ++id) {
            if (done[id] || !legal_before(id, first) || !resident_gate(id, false))
                continue;
            m.current_gate = id;
            resident_gate(id, true);
            completed(id);
        }
        m.current_gate = first;
    }
    // A writable wire can stop at useful nodes on its way to the current
    // interaction. Each pulled gate commutes past every still-pending gate;
    // the migrant then continues, without an eager return to its home.
    bool move_with_stops(Id q, Id destination, Id first) {
        const Id end = Id(std::min<size_t>(c.gates.size(), size_t(first) + policy.lookahead + 1));
        path_hints.clear();
        for (Id id = first + 1; policy.reuse_transfers && id < end; ++id) {
            auto wires = c.args(c.gates[id]);
            if (done[id] || wires.size() < 2 || std::find(wires.begin(), wires.end(), q) == wires.end() ||
                !legal_before(id, first))
                continue;
            Id host = none;
            for (Id other : wires)
                if (other != q) {
                    if (host == none)
                        host = here(other);
                    else if (host != here(other)) {
                        host = none;
                        break;
                    }
                }
            if (host != none &&
                (m.storage(host) != none || m.clean_data(host) != none || m.free_count(host) >= 2))
                path_hints.push_back(host);
        }
        const auto path = m.transfer_path(here(q), destination, path_hints);
        for (size_t position = 1; position + 1 < path.size(); ++position) {
            Id node = path[position];
            for (Id id = first + 1; id < end; ++id) {
                const auto& g = c.gates[id];
                auto wires = c.args(g);
                if (done[id] || wires.size() < 2 ||
                    std::find(wires.begin(), wires.end(), q) == wires.end() ||
                    !std::all_of(wires.begin(), wires.end(),
                                 [&](Id other) { return other == q || here(other) == node; }) ||
                    !legal_before(id, first))
                    continue;
                // A stop must not exchange an unrelated data wire. Reserve a
                // genuine landing plus an interface for the onward transfer.
                Id landing = m.storage(node);
                if (landing == none)
                    landing = m.clean_data(node);
                if (landing == none && m.free_count(node) < 2)
                    continue;
                if (here(q) != node) {
                    clear_interfaces(here(q), node);
                    if (!m.can_prepare(here(q), node))
                        continue;
                    landing = m.storage(node);
                    if (landing == none)
                        landing = m.clean_data(node);
                    if (landing == none && m.free_count(node) < 2)
                        continue;
                    m.primary[q] = m.teleport(m.primary[q], node, landing);
                    ++m.metrics.blocks;
                }
                m.current_gate = id;
                gate(id); // All primary operands are local at this waypoint.
                completed(id);
                m.current_gate = first;
            }
        }
        clear_interfaces(here(q), destination, q);
        // Parking a resident primary can consume the vacancy that made the
        // migration feasible. Reclaim a Cat/predicate above, or use a Cat visit
        // below; never exchange a gate operand or a still-encoded data wire.
        if (here(q) != destination && !landing_available(q, destination))
            return false;
        m.move_primary(q, destination, c.args(c.gates[first]));
        return true;
    }
    // Cache a conjunction until a control changes. Computing the predicate
    // at the source makes its lifetime independent of writes to the target.
    bool use_product(std::span<const Id> w) {
        auto controls = w.first(w.size() - 1);
        Id target = w.back(), dst = here(target);
        std::vector<Id> all(controls.begin(), controls.end());
        std::sort(all.begin(), all.end());
        bool subsets = policy.opportunistic && policy.reuse_transfers;
        if (!subsets && (here(controls.front()) == dst ||
                         !std::all_of(controls.begin(), controls.end(),
                                      [&](Id q) { return here(q) == here(controls.front()); })))
            return false;
        struct Cover {
            std::vector<Id> signals, missing;
            bool cached = false;
        };
        auto cover = [&] {
            Cover result;
            std::vector<bool> covered(c.qubits);
            for (const auto& p : products) {
                if (m.node[p.slot] != dst || (!subsets && p.controls != all) ||
                    !std::includes(all.begin(), all.end(), p.controls.begin(), p.controls.end()) ||
                    std::all_of(p.controls.begin(), p.controls.end(), [&](Id q) { return covered[q]; }))
                    continue;
                result.signals.push_back(p.slot);
                result.cached = true;
                for (Id q : p.controls)
                    covered[q] = true;
            }
            // Cached predicates can overlap: (a AND b) AND (b AND c) is
            // exactly a AND b AND c, including on coherent quantum inputs.
            if (!subsets && !result.cached) {
                result.missing = all;
                return result;
            }
            for (Id q : all)
                if (!covered[q]) {
                    if (Id slot = replica(q, dst); slot != none)
                        result.signals.push_back(slot);
                    else
                        result.missing.push_back(q);
                }
            return result;
        };
        auto plan = cover();
        if (!plan.missing.empty()) {
            auto key = plan.missing;
            Id src = here(key.front());
            if (key.size() < 2 ||
                !std::all_of(key.begin(), key.end(), [&](Id q) { return here(q) == src; }))
                return false;
            // A future gate may add other controls or use a different target.
            // Only this subset must survive unchanged; normal invalidation
            // retires it before a write to any of its constituent controls.
            Id first = key.front();
            size_t begin = cursor[first] + 1,
                   limit = std::min(uses[first].size(), begin + policy.lookahead);
            bool reused = false;
            for (size_t i = begin; i < limit; ++i) {
                if (policy.opportunistic && done[uses[first][i]])
                    continue;
                const auto& next = c.gates[uses[first][i]];
                auto args = c.args(next);
                if (axis(next.op, Id(std::find(args.begin(), args.end(), first) - args.begin()),
                         next.count) != Axis::Z)
                    break;
                if (next.op == Op::MCX && (subsets || args.size() == w.size()) &&
                    here(args.back()) == dst && std::all_of(key.begin(), key.end(), [&](Id q) {
                        return std::find(args.begin(), args.end() - 1, q) != args.end() - 1;
                    })) {
                    reused = true;
                    break;
                }
            }
            if (!reused)
                return false;
            clear_interfaces(src, dst);
            if (!m.can_prepare(src, dst))
                return false;
            // Clearing a path may retire an earlier predicate or Cat member.
            // Recompute the cover before reserving any new communication.
            plan = cover();
            if (plan.missing != key)
                return false;
            std::vector<Id> physical;
            for (Id q : key)
                physical.push_back(m.primary[q]);
            Id slot = m.share_product(physical, dst);
            ++m.metrics.blocks;
            products.push_back({std::move(key), std::move(physical), slot});
            plan = cover();
        }
        if (!plan.cached || !plan.missing.empty())
            return false;
        bool encoded = basis[target] == Axis::X;
        if (encoded)
            m.local(Op::H, {m.primary[target]});
        plan.signals.push_back(m.primary[target]);
        m.local(plan.signals.size() == 2 ? Op::CX : Op::MCX, plan.signals);
        if (encoded)
            m.local(Op::H, {m.primary[target]});
        return true;
    }
    bool gate(Id id) {
        const auto& g = c.gates[id];
        const auto w = c.args(g);
        for (Id i = 0; i < w.size(); ++i) {
            Axis mode = axis(g.op, i, g.count);
            if (mode != Axis::Z)
                invalidate(w[i]);
            if (basis[w[i]] != Axis::Other && basis[w[i]] != mode) {
                Id host = writable_site(w[i], id);
                if (host != here(w[i]))
                    invalidate(w[i]);
                release(w[i], host);
            }
        }
        if (g.op == Op::Barrier ||
            std::all_of(w.begin() + 1, w.end(), [&](Id q) { return here(q) == here(w[0]); })) {
            execute(g, w);
            return true;
        }
        if (g.op == Op::MCX && use_product(w))
            return true;
        if (policy.opportunistic && resident_gate(id, true))
            return true;
        Visit best;
        // At most two nodes can each own all the other operands. Count their
        // multiplicities in one pass, also for large raw controlled gates.
        Id a = here(w[0]), b = none, count_a = 0, count_b = 0, ia = 0, ib = 0;
        for (Id i = 0; i < w.size(); ++i) {
            Id n = here(w[i]);
            if (n == a) {
                ++count_a;
                ia = i;
            } else if (n == b || b == none) {
                b = n;
                ++count_b;
                ib = i;
            } else {
                count_a = count_b = 0;
                break;
            }
        }
        if (count_a == 1)
            candidate(best, w[ia], b, axis(g.op, ia, g.count));
        if (count_b == 1)
            candidate(best, w[ib], a, axis(g.op, ib, g.count));
        if (best.q == none) {
            release_all();
            ++m.metrics.blocks;
            return g.op == Op::MCX &&
                   (route_phase_tree(c, id, m) || route_parities(c, std::span(&id, 1), m));
        }
        Id q = best.q, dst = best.host, slot = none;
        if (best.move) {
            invalidate(q);
            release(q);
            if (policy.opportunistic)
                best.move = move_with_stops(q, dst, id);
            else {
                clear_interfaces(here(q), dst);
                m.move_primary(q, dst);
            }
            if (best.move) {
                ++m.metrics.blocks;
                slot = m.primary[q];
            }
        }
        if (!best.move) {
            Id pos = q == w[ia] ? ia : ib;
            slot = copy(q, axis(g.op, pos, g.count), dst);
        }
        execute(g, w, q, slot);
        return true;
    }

  public:
    VisitRouter(const Circuit& ir, Machine& machine, const MeshPolicy& p, bool back)
        : c(ir), m(machine), policy(p), restore(back), uses(c.qubits), cursor(c.qubits), copies(c.qubits),
          basis(c.qubits, Axis::Other), done(policy.opportunistic ? c.gates.size() : 0) {
        if (policy.relay_cats || policy.opportunistic)
            cats.emplace(m);
        for (Id i = 0; i < c.gates.size(); ++i)
            for (Id q : c.args(c.gates[i]))
                uses[q].push_back(i);
    }
    bool run() {
        m.adaptive_links = true;
        if (policy.opportunistic)
            m.epr_paths = true;
        m.idle_data = policy.opportunistic && policy.reuse_transfers;
        m.expand_local_toffoli = true;
        for (Id i = 0; i < c.gates.size(); ++i) {
            if (policy.opportunistic && done[i])
                continue;
            m.current_gate = i;
            if (policy.opportunistic)
                consume_resident(i);
            if (!gate(i))
                return false;
            if (policy.opportunistic) {
                completed(i);
                continue;
            }
            for (Id q : c.args(c.gates[i]))
                if (++cursor[q] == uses[q].size())
                    release(q);
        }
        release_all();
        return true;
    }
};
} // namespace
bool route_mesh_visits(const Circuit& c, Machine& m, const MeshPolicy& policy, bool restore) {
    return VisitRouter(c, m, policy, restore).run();
}
} // namespace dqc
