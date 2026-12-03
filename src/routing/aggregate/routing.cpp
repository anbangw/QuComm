#include "dqc/routing/communication.hpp"
#include <algorithm>
#include <cmath>

namespace dqc {
namespace {
struct Copy {
    Id slot, parent;
};
class Router {
    const Circuit& c;
    Machine& m;
    const Device& d;
    bool optimize;
    std::vector<std::vector<Copy>> copies;
    std::vector<Id> remaining;
    std::vector<unsigned char> writable;
    std::vector<std::vector<Id>> uses;
    std::vector<Id> sequence, in_block, future_node;
    Id next_use(Id q) const {
        if (!remaining[q])
            return none;
        return sequence[uses[q][uses[q].size() - remaining[q]]];
    }
    Id here(Id q) const {
        return m.node[m.primary[q]];
    }
    Id at(Id q, Id n, bool read = true) const {
        if (here(q) == n)
            return m.primary[q];
        if (read)
            for (auto v : copies[q])
                if (m.node[v.slot] == n)
                    return v.slot;
        return none;
    }
    void clear(Id q) {
        for (auto i = copies[q].rbegin(); i != copies[q].rend(); ++i)
            m.unshare(i->parent, i->slot);
        copies[q].clear();
    }
    void clear_all() {
        for (Id q = 0; q < c.qubits; ++q)
            if (!copies[q].empty())
                clear(q);
    }
    void interface(Id n) {
        if (m.spare_port(n) != none)
            return;
        // Retire complete trees so a correction never refers to an evicted parent.
        Id victim = none;
        for (Id q = 0; q < c.qubits; ++q) {
            bool occupies = std::any_of(copies[q].begin(), copies[q].end(), [&](Copy v) {
                return m.node[v.slot] == n &&
                       std::find(m.ports[n].begin(), m.ports[n].end(), v.slot) != m.ports[n].end();
            });
            if (occupies && (victim == none || next_use(q) > next_use(victim)))
                victim = q;
        }
        if (victim != none) {
            clear(victim);
            return;
        }
    }
    void path_ready(Id a, Id b) {
        interface(a);
        while (a != b) {
            a = d.step(a, b);
            interface(a);
        }
    }
    Id nearest(Id q, Id n) const {
        Id best = m.primary[q];
        if (optimize)
            for (auto v : copies[q])
                if (m.spare_port(m.node[v.slot]) != none &&
                    d.dist(m.node[v.slot], n) < d.dist(m.node[best], n))
                    best = v.slot;
        return best;
    }
    Id share_to(Id q, Id n) {
        if (Id s = at(q, n); s != none)
            return s;
        Id src = nearest(q, n);
        path_ready(m.node[src], n);
        // Releasing an intermediate copy can also retire its descendants.
        src = nearest(q, n);
        path_ready(m.node[src], n);
        src = nearest(q, n);
        // Grow a cat tree hop by hop when the relay can hold a copy and
        // still drive its interface. The intermediate copy remains reusable.
        while (m.node[src] != n) {
            Id hop = d.step(m.node[src], n);
            if (hop != n && m.free_count(hop) < 2) {
                for (Id r = 0; r < c.qubits && m.free_count(hop) < 2; ++r)
                    if (r != q && std::any_of(copies[r].begin(), copies[r].end(),
                                              [&](Copy v) { return m.node[v.slot] == hop; }))
                        clear(r);
                if (m.free_count(hop) < 2)
                    hop = n;
            }
            Id s = m.share(src, hop, q);
            copies[q].push_back({s, src});
            src = s;
        }
        return src;
    }
    Id anchor(const Collective& b) {
        for (Id q : b.wires) {
            writable[q] = 0;
            in_block[q] = 0;
        }
        for (Id id : b.gates) {
            auto& g = c.gates[id];
            auto w = c.args(g);
            for (Id i = 0; i < w.size(); ++i) {
                ++in_block[w[i]];
                if (axis(g.op, i, g.count) != Axis::Z)
                    writable[w[i]] = 1;
            }
        }
        for (Id q : b.wires) {
            future_node[q] = none;
            if (!optimize || !writable[q])
                continue;
            size_t index = uses[q].size() - remaining[q] + in_block[q];
            for (; index < uses[q].size(); ++index) {
                const auto& next = c.gates[uses[q][index]];
                if (next.count == 2 && next.op != Op::Barrier) {
                    future_node[q] = here(next.wire[next.wire[0] == q ? 1 : 0]);
                    break;
                }
                if (next.count > 2)
                    break;
            }
        }
        Id best = 0;
        double low = INFINITY, best_future = INFINITY;
        for (Id n = 0; n < d.size(); ++n) {
            double score = 0, onward = 0;
            Id foreign = 0, writes = 0;
            for (Id q : b.wires) {
                if (future_node[q] != none)
                    onward += d.dist(n, future_node[q]);
                Id src = writable[q] ? m.primary[q] : nearest(q, n);
                if (at(q, n, !writable[q]) != none)
                    continue;
                ++foreign;
                writes += writable[q];
                score += optimize ? d.dist(m.node[src], n) : 1;
            }
            Id cap = d.ports[n] + d.buffers[n];
            if (foreign > cap)
                score += foreign - cap;
            score += double(writes) / (2.0 * (b.wires.size() + 1));
            if (score < low || (score == low && onward < best_future)) {
                low = score;
                best = n;
                best_future = onward;
            }
        }
        return best;
    }
    void move(Id q, Id host, Id keep) {
        if (here(q) == host)
            return;
        path_ready(here(q), host);
        Id victim = none;
        if (m.free_count(host) < 2) {
            clear_all();
            if (optimize)
                for (Id r = 0; r < c.qubits; ++r)
                    if (r != keep && here(r) == host && (victim == none || next_use(r) > next_use(victim)))
                        victim = r;
        }
        m.move_primary(q, host, std::span(&keep, 1), victim);
    }
    void two(Id id, Id host) {
        const auto& g = c.gates[id];
        Id a = g.wire[0], b = g.wire[1];
        bool diagonal = axis(g.op, 1, 2) == Axis::Z;
        if (!diagonal)
            clear(b);
        if (optimize) {
            // Execute along a shortest path if it reaches a partner before the hub.
            Id na = here(a), nb = here(b);
            if (at(a, nb) != none)
                host = nb;
            else if (diagonal && at(b, na) != none)
                host = na;
            else if (d.dist(na, nb) + d.dist(nb, host) <= d.dist(na, host))
                host = nb;
            else if (diagonal && d.dist(nb, na) + d.dist(na, host) <= d.dist(nb, host))
                host = na;
        }
        // A qubit read early in this block can be written later. Migrate it once
        // if the block can hold it, avoiding a cat copy followed by teleportation.
        if (writable[a] && here(a) != host && m.free_count(host) >= 2) {
            clear(a);
            move(a, host, b);
        }
        if (!diagonal && here(b) != host) {
            // Keep both operands executable even on a full single-interface node.
            if (m.free_count(host) < 2 && here(a) == host && m.data[host].size() == 1)
                host = here(b);
            move(b, host, a);
        }
        // A diagonal gate can use either endpoint as the read-only control.
        if (diagonal && at(a, host) == none && at(b, host) == none && m.free_count(host) < 2)
            host = here(b);
        Id sa = share_to(a, host), sb = diagonal ? share_to(b, host) : m.primary[b];
        if (at(a, host) == none) {
            // A path that evicted the first copy cannot be used for this gate.
            host = here(b);
            sa = share_to(a, host);
            sb = m.primary[b];
        }
        m.current_gate = id;
        m.local(g.op, {sa, sb}, g.angle);
    }
    void raw(std::span<const Id> ids) {
        clear_all();
        if (optimize && route_parities(c, ids, m))
            return;
        for (Id id : ids) {
            auto w = c.args(c.gates[id]);
            if (optimize && ids.size() > 1 && route_parities(c, std::span(&id, 1), m))
                continue;
            if (route_independent_parities(c, std::span(&id, 1), m))
                continue;
            Circuit lowered(c.qubits);
            lower_mcx(lowered, w.first(w.size() - 1), w.back());
            Mapping current;
            for (Id s : m.primary)
                current.push_back(m.node[s]);
            auto bs = fuse_collectives(lowered, current, d);
            Router sub(lowered, m, optimize);
            sub.run(bs, false);
        }
    }

  public:
    Router(const Circuit& circuit, Machine& machine, bool routing)
        : c(circuit), m(machine), d(m.device), optimize(routing), copies(c.qubits), remaining(c.qubits),
          writable(c.qubits), uses(c.qubits), sequence(c.gates.size()), in_block(c.qubits),
          future_node(c.qubits) {
        for (auto& g : c.gates)
            for (Id q : c.args(g))
                ++remaining[q];
    }
    bool diagonal_runs(const std::vector<Collective>& blocks) {
        for (auto& g : c.gates)
            if (g.op == Op::Barrier || g.count > 2 || (g.count == 2 && axis(g.op, 1, 2) != Axis::Z))
                return false;
        // A diagonal fanout is executable with one cat tree rooted at either
        // endpoint. Preserve that tree across destinations until a write fence.
        std::vector<Id> order;
        order.reserve(c.gates.size());
        for (const auto& b : blocks)
            for (Id id : b.gates) {
                sequence[id] = Id(order.size());
                order.push_back(id);
                for (Id q : c.args(c.gates[id]))
                    uses[q].push_back(id);
            }
        for (Id i = 0; i < c.gates.size();) {
            const auto& g = c.gates[order[i]];
            m.current_gate = order[i];
            if (g.count == 1 || here(g.wire[0]) == here(g.wire[1])) {
                if (g.count == 1 && axis(g.op, 0, 1) != Axis::Z)
                    clear(g.wire[0]);
                physical_gate(c, order[i], m);
                for (Id q : c.args(g))
                    if (--remaining[q] == 0)
                        clear(q);
                ++i;
                continue;
            }
            Id pivot = g.wire[0], dst = here(g.wire[1]), end = i + 1;
            for (Id k = 0; k < 2; ++k) {
                Id q = g.wire[k], peer = here(g.wire[1 - k]), j = i + 1;
                while (j < c.gates.size()) {
                    const auto& h = c.gates[order[j]];
                    if (h.count != 2 || !((h.wire[0] == q && here(h.wire[1]) == peer) ||
                                          (h.wire[1] == q && here(h.wire[0]) == peer)))
                        break;
                    ++j;
                }
                if (j > end || (j == end && at(q, peer) != none)) {
                    pivot = q;
                    dst = peer;
                    end = j;
                }
            }
            Id copy = share_to(pivot, dst);
            ++m.metrics.blocks;
            for (; i < end; ++i) {
                const auto& h = c.gates[order[i]];
                m.current_gate = order[i];
                Id a = h.wire[0], b = h.wire[1];
                m.local(h.op, {a == pivot ? copy : m.primary[a], b == pivot ? copy : m.primary[b]},
                        h.angle);
                if (--remaining[a] == 0)
                    clear(a);
                if (--remaining[b] == 0)
                    clear(b);
            }
        }
        clear_all();
        return true;
    }
    void run(const std::vector<Collective>& blocks, bool restore_blocks) {
        Id position = 0;
        for (const auto& b : blocks)
            for (Id id : b.gates) {
                sequence[id] = position++;
                for (Id q : c.args(c.gates[id]))
                    uses[q].push_back(id);
            }
        for (size_t bi = 0; bi < blocks.size(); ++bi) {
            const auto& b = blocks[bi];
            if (optimize && std::all_of(b.gates.begin(), b.gates.end(),
                                        [&](Id id) { return c.gates[id].op == Op::MCX; })) {
                std::vector<Id> ids = b.gates;
                while (bi + 1 < blocks.size() &&
                       std::all_of(blocks[bi + 1].gates.begin(), blocks[bi + 1].gates.end(),
                                   [&](Id id) { return c.gates[id].op == Op::MCX; })) {
                    ++bi;
                    ids.insert(ids.end(), blocks[bi].gates.begin(), blocks[bi].gates.end());
                }
                ++m.metrics.blocks;
                raw(ids);
                for (Id id : ids)
                    for (Id q : c.args(c.gates[id]))
                        --remaining[q];
                continue;
            }
            if (b.nonlocal)
                ++m.metrics.blocks;
            Id host = b.nonlocal ? anchor(b) : m.node[m.home[b.wires.front()]];
            if (!b.nonlocal)
                for (Id q : b.wires) {
                    writable[q] = 0;
                    in_block[q] = 0;
                }
            for (size_t i = 0; i < b.gates.size();) {
                Id id = b.gates[i];
                const auto& g = c.gates[id];
                m.current_gate = id;
                if (g.op == Op::MCX) {
                    size_t end = i + 1;
                    while (end < b.gates.size() && c.gates[b.gates[end]].op == Op::MCX)
                        ++end;
                    raw(std::span(b.gates).subspan(i, end - i));
                    for (; i < end; ++i)
                        for (Id q : c.args(c.gates[b.gates[i]]))
                            --remaining[q];
                    continue;
                }
                if (g.op == Op::Barrier) {
                    for (Id q : c.args(g))
                        clear(q);
                    physical_gate(c, id, m);
                } else if (g.count == 1) {
                    Id q = g.wire[0];
                    if (axis(g.op, 0, 1) != Axis::Z)
                        clear(q);
                    physical_gate(c, id, m);
                } else
                    two(id, host);
                for (Id q : c.args(g))
                    if (--remaining[q] == 0)
                        clear(q);
                ++i;
            }
            if (!optimize && restore_blocks && b.nonlocal) {
                clear_all();
                m.restore();
            }
        }
        clear_all();
    }
};
} // namespace
void route_collectives(const Circuit& c, const std::vector<Collective>& b, Machine& m, bool optimize) {
    Router router(c, m, optimize);
    if (!optimize || !router.diagonal_runs(b))
        router.run(b, true);
}
} // namespace dqc
