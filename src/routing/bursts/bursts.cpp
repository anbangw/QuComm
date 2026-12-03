#include "compiler/backend.hpp"
#include <algorithm>
#include <unordered_map>

namespace dqc {
namespace {
using Key = std::uint64_t;
Key key(Id q, Id n) {
    return (Key(q) << 32) | n;
}
struct Pair {
    Id q, n;
};
std::vector<Pair> pairs(const Block& b, const Circuit& c, const Mapping& map) {
    if (!b.remote_gates)
        return {};
    if (b.source != none)
        return {{b.source, b.peer}};
    const auto& g = c.gates[b.gates.front()];
    return {{g.wire[0], map[g.wire[1]]}, {g.wire[1], map[g.wire[0]]}};
}
bool fits(const Block& b, Pair p, const Circuit& c, const Mapping& map) {
    if (b.remote_gates) {
        if (b.source != none)
            return b.source == p.q && b.peer == p.n;
        auto w = c.gates[b.gates.front()].wire;
        return (w[0] == p.q && map[w[1]] == p.n) || (w[1] == p.q && map[w[0]] == p.n);
    }
    if (c.gates[b.gates.front()].op == Op::Barrier)
        return false;
    if (b.access.size() == 1 && b.access[0].qubit == p.q)
        return true;
    return std::all_of(b.access.begin(), b.access.end(), [&](auto a) { return map[a.qubit] == p.n; });
}
// Sparse clearing keeps probing proportional to the part of the circuit examined.
struct Mask {
    explicit Mask(size_t n) : value(n) {}
    std::vector<unsigned> value;
    std::vector<Id> touched;
    void add(const Block& b) {
        for (auto [q, m] : b.access) {
            if (!value[q])
                touched.push_back(q);
            value[q] |= m;
        }
    }
    void clear() {
        for (Id q : touched)
            value[q] = 0;
        touched.clear();
    }
    bool commutes(const Block& b) const {
        for (auto [q, m] : b.access)
            if (value[q] && (value[q] != m || (m != 1 && m != 2)))
                return false;
        return true;
    }
};
struct Candidate {
    std::vector<Id> ids;
    Id count = 0;
    Pair pair{none, none};
};
std::vector<Block> sweep(std::vector<Block> in, const Circuit& c, const Mapping& map, Id window,
                         bool reverse) {
    if (reverse)
        std::reverse(in.begin(), in.end());
    std::unordered_map<Key, Id> last;
    for (Id i = 0; i < in.size(); ++i)
        for (auto p : pairs(in[i], c, map))
            last[key(p.q, p.n)] = i;
    std::vector<Id> next(in.size() + 1);
    for (Id i = 0; i < in.size(); ++i)
        next[i] = i + 1;
    // Disjoint-set successor skips removed units across overlapping probes.
    auto live = [&](Id x) {
        Id root = x;
        while (root < in.size() && in[root].gates.empty())
            root = next[root];
        while (x != root) {
            Id y = next[x];
            next[x] = root;
            x = y;
        }
        return root;
    };
    Mask skipped(c.qubits);
    std::vector<Block> out;
    out.reserve(in.size());
    for (Id i = live(0); i < in.size(); i = live(next[i])) {
        if (!in[i].remote_gates) {
            out.push_back(std::move(in[i]));
            continue;
        }
        Candidate best;
        for (auto p : pairs(in[i], c, map)) {
            Candidate trial{{i}, in[i].remote_gates, p};
            size_t committed = 1;
            Id misses = 0, end = last[key(p.q, p.n)];
            for (Id j = live(next[i]); j <= end; j = live(next[j])) {
                const auto& b = in[j];
                if (fits(b, p, c, map) && skipped.commutes(b)) {
                    trial.ids.push_back(j);
                    if (b.remote_gates) {
                        trial.count += b.remote_gates;
                        committed = trial.ids.size();
                        misses = 0;
                    }
                } else {
                    skipped.add(b);
                    if ((skipped.value[p.q] & 4) || (skipped.value[p.q] & 3) == 3)
                        break;
                }
                if (window && ++misses > window)
                    break;
            }
            skipped.clear();
            trial.ids.resize(committed);
            if (trial.count > best.count ||
                (trial.count == best.count && trial.ids.back() < best.ids.back()))
                best = std::move(trial);
        }
        if (best.ids.size() == 1) {
            out.push_back(std::move(in[i]));
            continue;
        }
        Block b;
        b.source = best.pair.q;
        b.peer = best.pair.n;
        b.remote_gates = best.count;
        if (reverse)
            std::reverse(best.ids.begin(), best.ids.end());
        for (Id j : best.ids) {
            skipped.add(in[j]);
            b.gates.insert(b.gates.end(), in[j].gates.begin(), in[j].gates.end());
            in[j].gates.clear();
        }
        for (Id q : skipped.touched)
            b.access.push_back({q, skipped.value[q]});
        skipped.clear();
        out.push_back(std::move(b));
    }
    if (reverse)
        std::reverse(out.begin(), out.end());
    return out;
}
} // namespace
std::vector<Block> aggregate_bursts(const Circuit& c, const Mapping& map, BurstOptions opt) {
    std::vector<Block> blocks;
    blocks.reserve(c.gates.size());
    for (Id i = 0; i < c.gates.size(); ++i) {
        auto& g = c.gates[i];
        auto w = c.args(g);
        Block b;
        b.remote_gates = remote(c, g, map);
        b.gates.push_back(i);
        for (Id j = 0; j < w.size(); ++j)
            b.access.push_back({w[j], unsigned(axis(g.op, j, g.count))});
        blocks.push_back(std::move(b));
    }
    blocks = sweep(std::move(blocks), c, map, opt.window, false);
    for (Id i = 0; i < opt.refinements; ++i) {
        auto before = blocks.size();
        blocks = sweep(std::move(blocks), c, map, opt.window, true);
        blocks = sweep(std::move(blocks), c, map, opt.window, false);
        if (blocks.size() == before)
            break;
    }
    for (auto& b : blocks)
        if (b.remote_gates && b.source == none) {
            auto w = c.gates[b.gates.front()].wire;
            b.source = w[0];
            b.peer = map[w[1]];
        }
    return blocks;
}
Scheme assign_burst(const Circuit& c, const Mapping& m, const Block& b) {
    if (!b.remote_gates)
        return Scheme::Local;
    bool z = true, x = true;
    for (Id id : b.gates) {
        const auto& g = c.gates[id];
        auto w = c.args(g);
        for (Id j = 0; j < w.size(); ++j)
            if (w[j] == b.source) {
                Axis a = axis(g.op, j, g.count);
                z &= a == Axis::Z;
                x &= a == Axis::X;
                // The AutoComm assignment supports reversed CX and symmetric CZ.
                if (remote(c, g, m) && j == 1 && g.op == Op::CRz)
                    z = false;
            }
    }
    return z ? Scheme::CatZ : x ? Scheme::CatX : Scheme::Teleport;
}
void physical_gate(const Circuit& c, Id id, Machine& m) {
    m.current_gate = id;
    const auto& g = c.gates[id];
    if (g.count == 1) {
        m.local(g.op, {m.primary[g.wire[0]]}, g.angle);
        return;
    }
    if (g.count == 2) {
        m.local(g.op, {m.primary[g.wire[0]], m.primary[g.wire[1]]}, g.angle);
        return;
    }
    std::vector<Id> slots;
    for (Id q : c.args(g))
        slots.push_back(m.primary[q]);
    m.local(g.op, slots, g.angle);
}
void single_remote_gate(const Circuit& c, Id id, Machine& m) {
    const Gate& g = c.gates[id];
    Id a = m.primary[g.wire[0]], b = m.primary[g.wire[1]];
    if (g.op == Op::Barrier || m.node[a] == m.node[b]) {
        physical_gate(c, id, m);
        return;
    }
    Id rep = m.share(a, m.node[b]);
    m.current_gate = id;
    m.local(g.op, {rep, b}, g.angle);
    m.unshare(a, rep);
}
void gate_by_gate(const Circuit& c, Machine& m, bool swap) {
    for (Id i = 0; i < c.gates.size(); ++i) {
        const auto& g = c.gates[i];
        m.current_gate = i;
        if (g.count == 1 || g.op == Op::Barrier) {
            physical_gate(c, i, m);
            continue;
        }
        Id a = g.wire[0], b = g.wire[1];
        if (m.node[m.primary[a]] == m.node[m.primary[b]]) {
            physical_gate(c, i, m);
            continue;
        }
        ++m.metrics.blocks;
        if (swap) {
            Id dst = m.node[m.primary[b]], victim = none;
            for (Id q = 0; q < m.primary.size(); ++q)
                if (q != b && m.node[m.primary[q]] == dst) {
                    victim = q;
                    break;
                }
            if (victim != none) {
                m.exchange(m.primary[a], m.primary[victim]);
                std::swap(m.primary[a], m.primary[victim]);
                physical_gate(c, i, m);
                continue;
            }
        }
        single_remote_gate(c, i, m);
    }
}
void schedule_bursts(const Circuit& c, const Mapping& map, const std::vector<Block>& blocks, Machine& m,
                     bool fuse, decltype(&assign_burst) assignment) {
    detail::schedule_burst_range(c, map, blocks, m, fuse, assignment);
}
void detail::schedule_burst_range(const Circuit& c, const Mapping& map, std::span<const Block> blocks,
                                  Machine& m, bool fuse, decltype(&assign_burst) assignment) {
    std::vector<Id> visiting(c.qubits, none);
    std::vector<Id> visit_cx(c.qubits);
    auto back = [&](Id q) {
        if (visiting[q] == none)
            return;
        auto before = m.metrics.epr();
        m.primary[q] = m.teleport(m.primary[q], map[q], m.home[q]);
        auto cost = m.metrics.epr() - before + visiting[q];
        m.metrics.peak_remote_cx_per_epr =
            std::max(m.metrics.peak_remote_cx_per_epr, double(visit_cx[q]) / cost);
        visiting[q] = none;
    };
    for (const auto& b : blocks) {
        auto s = assignment(c, map, b);
        m.current_gate = b.gates.front();
        for (auto [q, mask] : b.access) {
            (void)mask;
            if (s != Scheme::Teleport || q != b.source)
                back(q);
        }
        if (s == Scheme::Local) {
            for (Id id : b.gates)
                physical_gate(c, id, m);
            continue;
        }
        ++m.metrics.blocks;
        Id cx = 0;
        for (Id id : b.gates)
            if (remote(c, c.gates[id], map))
                cx += c.gates[id].cx_count;
        auto before = m.metrics.epr();
        if (s == Scheme::Teleport && m.node[m.primary[b.source]] != b.peer && m.free_count(b.peer) < 2) {
            // Returning a completed visit frees a slot for the next outbound TP.
            for (Id q = 0; q < c.qubits && m.free_count(b.peer) < 2; ++q)
                if (visiting[q] != none && m.node[m.primary[q]] == b.peer)
                    back(q);
            before = m.metrics.epr();
        }
        if (s == Scheme::Teleport && (m.free_count(b.peer) >= 2 || m.node[m.primary[b.source]] == b.peer)) {
            Id q = b.source;
            if (visiting[q] != none) {
                double density = double(visit_cx[q]) / std::max<Id>(1, visiting[q]);
                m.metrics.peak_remote_cx_per_epr = std::max(m.metrics.peak_remote_cx_per_epr, density);
            }
            if (m.node[m.primary[q]] != b.peer)
                m.primary[q] = m.teleport(m.primary[q], b.peer);
            visiting[q] = Id(m.metrics.epr() - before);
            visit_cx[q] = cx;
            for (Id id : b.gates)
                physical_gate(c, id, m);
            if (!fuse)
                back(q);
        } else if (s == Scheme::Teleport) {
            back(b.source);
            for (Id id : b.gates) {
                if (remote(c, c.gates[id], map))
                    single_remote_gate(c, id, m);
                else
                    physical_gate(c, id, m);
            }
        } else {
            Id main = m.primary[b.source];
            if (s == Scheme::CatX)
                m.local(Op::H, {main});
            Id rep = m.share(main, b.peer);
            if (s == Scheme::CatX)
                m.local(Op::H, {rep});
            m.primary[b.source] = rep;
            for (Id id : b.gates)
                physical_gate(c, id, m);
            m.primary[b.source] = main;
            if (s == Scheme::CatX)
                m.local(Op::H, {rep});
            m.unshare(main, rep);
            if (s == Scheme::CatX)
                m.local(Op::H, {main});
            auto cost = m.metrics.epr() - before;
            m.metrics.peak_remote_cx_per_epr =
                std::max(m.metrics.peak_remote_cx_per_epr, double(cx) / cost);
        }
    }
    for (Id q = 0; q < c.qubits; ++q)
        back(q);
}
} // namespace dqc

namespace dqc {
std::vector<Block> split_cat_bursts(const Circuit& c, const Mapping& m, const std::vector<Block>& blocks) {
    std::vector<Block> out;
    for (const auto& b : blocks) {
        if (assign_burst(c, m, b) != Scheme::Teleport) {
            out.push_back(b);
            continue;
        }
        Block part;
        Scheme mode = Scheme::Local;
        auto flush = [&] {
            if (part.gates.empty())
                return;
            if (part.remote_gates) {
                part.source = b.source;
                part.peer = b.peer;
            }
            out.push_back(std::move(part));
            part = {};
            mode = Scheme::Local;
        };
        for (Id id : b.gates) {
            auto& g = c.gates[id];
            auto w = c.args(g);
            bool nonlocal = remote(c, g, m);
            std::vector<Access> access;
            for (Id i = 0; i < w.size(); ++i)
                access.push_back({w[i], unsigned(axis(g.op, i, g.count))});
            Block single{{id}, access, b.source, b.peer, Id(nonlocal)};
            Scheme role = nonlocal ? assign_burst(c, m, single) : Scheme::Local;
            if (!nonlocal && w.size() == 1 && w[0] == b.source) {
                auto ax = axis(g.op, 0, 1);
                role = ax == Axis::Z ? Scheme::CatZ : ax == Axis::X ? Scheme::CatX : Scheme::Teleport;
            }
            if (role == Scheme::Teleport) {
                flush();
                if (nonlocal) {
                    single.source = w[0];
                    single.peer = m[w[1]];
                } else {
                    single.source = single.peer = none;
                }
                out.push_back(std::move(single));
                continue;
            }
            if (role != Scheme::Local && mode != Scheme::Local && role != mode)
                flush();
            if (role != Scheme::Local)
                mode = role;
            part.gates.push_back(id);
            part.remote_gates += nonlocal;
            for (auto a : access) {
                auto it = std::find_if(part.access.begin(), part.access.end(),
                                       [&](auto x) { return x.qubit == a.qubit; });
                if (it == part.access.end())
                    part.access.push_back(a);
                else
                    it->mask |= a.mask;
            }
        }
        flush();
    }
    return out;
}
} // namespace dqc
