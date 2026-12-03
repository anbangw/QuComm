#include "dqc/routing/communication.hpp"
#include <algorithm>
#include <numeric>

namespace dqc {
namespace {
Id host_cost(Id outside, Id capacity) {
    return outside + (outside > capacity ? outside - capacity : 0);
}
Id cost(Id total, std::span<const Id> counts, const Device& d) {
    Id best = none;
    for (Id n = 0; n < d.size(); ++n) {
        Id outside = total - counts[n], capacity = d.ports[n] + d.buffers[n];
        best = std::min(best, host_cost(outside, capacity));
    }
    return best;
}
struct Set {
    Set(Id width, Id nodes) : has(width), per_node(nodes) {}
    std::vector<unsigned char> has;
    std::vector<Id> per_node, wires;
    void insert(Id q, const Mapping& m) {
        if (!has[q]) {
            has[q] = 1;
            ++per_node[m[q]];
            wires.push_back(q);
        }
    }
    void reset() {
        for (Id q : wires)
            has[q] = 0;
        wires.clear();
        std::fill(per_node.begin(), per_node.end(), 0);
    }
    Id cost_in(const Device& d) const {
        return cost(Id(wires.size()), per_node, d);
    }
};
} // namespace
Id fusion_cost(std::span<const Id> wires, const Mapping& m, const Device& d) {
    Set s(Id(m.size()), d.size());
    for (Id q : wires)
        s.insert(q, m);
    return s.cost_in(d);
}
std::vector<Collective> fuse_collectives(const Circuit& c, const Mapping& m, const Device& d, Id window) {
    const Id size = Id(c.gates.size());
    std::vector<Id> next(size + 1);
    std::iota(next.begin(), next.end(), 0);
    auto live = [&](Id x) {
        Id r = x;
        while (next[r] != r)
            r = next[r];
        while (x != r) {
            Id y = next[x];
            next[x] = r;
            x = y;
        }
        return r;
    };
    Set core(c.qubits, d.size()), batch(c.qubits, d.size()), united(c.qubits, d.size());
    std::vector<unsigned> skipped(c.qubits);
    std::vector<Id> dirty, candidates;
    std::vector<Collective> out;
    std::vector<std::pair<Id, unsigned>> undo;
    auto barrier = [&](const Gate& g) {
        Id i = 0;
        for (Id q : c.args(g)) {
            unsigned updated = skipped[q] | unsigned(axis(g.op, i++, g.count));
            if (updated != skipped[q]) {
                if (!skipped[q])
                    dirty.push_back(q);
                undo.emplace_back(q, skipped[q]);
                skipped[q] = updated;
            }
        }
    };
    for (Id seed = live(0); seed < size; seed = live(seed)) {
        const auto& first = c.gates[seed];
        auto first_wires = c.args(first);
        Collective b{{seed}, {first_wires.begin(), first_wires.end()}, remote(c, first, m)};
        next[seed] = live(seed + 1);
        if (!b.nonlocal) {
            out.push_back(std::move(b));
            continue;
        }
        for (Id q : b.wires)
            core.insert(q, m);
        Id cursor = next[seed];
        while (cursor < size) {
            const Id base = core.cost_in(d);
            batch.reset();
            united.reset();
            for (Id q : core.wires)
                united.insert(q, m);
            undo.clear();
            size_t checkpoint = 0;
            candidates.clear();
            size_t accepted = 0;
            Id misses = 0;
            std::pair<Id, Id> packet{none, none};
            std::array<Id, 2> common{none, none};
            // Fixed-size batches bound speculative work. A successful prefix extends
            // the block and starts a new batch, so the final block size is unbounded.
            for (Id j = cursor; j < size && candidates.size() < 32; j = live(j + 1)) {
                const auto& g = c.gates[j];
                auto w = c.args(g);
                bool overlaps = false, can_pull = true;
                for (Id k = 0; k < w.size(); ++k) {
                    Id q = w[k];
                    overlaps |= core.has[q];
                    unsigned a = unsigned(axis(g.op, k, g.count));
                    if (skipped[q] && (a == 4 || skipped[q] != a))
                        can_pull = false;
                }
                // A new local operand is free when its node is already a minimizer of Eq. (1).
                bool local = !remote(c, g, m);
                bool covered = std::all_of(w.begin(), w.end(), [&](Id q) { return united.has[q]; });
                if (local && !covered && overlaps && can_pull) {
                    Id n = m[w.front()];
                    Id outside = Id(united.wires.size()) - united.per_node[n];
                    covered = host_cost(outside, d.ports[n] + d.buffers[n]) == united.cost_in(d);
                }
                if (!local && g.count == 2) {
                    std::pair<Id, Id> link = std::minmax(m[w[0]], m[w[1]]);
                    if (packet.first != none && packet != link && accepted)
                        break;
                    if (overlaps && can_pull) {
                        if (packet.first == none || link != packet)
                            common = g.wire;
                        else {
                            auto intersection = common;
                            for (Id& q : intersection)
                                if (q != w[0] && q != w[1])
                                    q = none;
                            if (intersection[0] == none && intersection[1] == none && accepted)
                                break;
                            common = intersection;
                        }
                        packet = link;
                    }
                }
                if (overlaps && can_pull && g.op != Op::Barrier && (!local || covered)) {
                    candidates.push_back(j);
                    for (Id q : w) {
                        batch.insert(q, m);
                        united.insert(q, m);
                    }
                    if (united.cost_in(d) < base + batch.cost_in(d) ||
                        (local && united.cost_in(d) == base)) {
                        accepted = candidates.size();
                        checkpoint = undo.size();
                    }
                    misses = 0;
                } else {
                    barrier(g);
                    if (window && ++misses >= window)
                        break;
                    bool blocked = std::all_of(core.wires.begin(), core.wires.end(), [&](Id q) {
                        return (skipped[q] & 4) || (skipped[q] & 3) == 3;
                    });
                    if (blocked)
                        break;
                }
            }
            if (!accepted)
                break;
            for (size_t k = 0; k < accepted; ++k) {
                Id j = candidates[k];
                b.gates.push_back(j);
                for (Id q : c.args(c.gates[j]))
                    core.insert(q, m);
                next[j] = live(j + 1);
            }
            cursor = live(candidates[accepted - 1] + 1);
            // Keep committed gap dependencies; undo only the speculative suffix.
            for (size_t j = undo.size(); j > checkpoint; --j) {
                auto [q, previous] = undo[j - 1];
                skipped[q] = previous;
            }
        }
        b.wires = core.wires;
        core.reset();
        for (Id q : dirty)
            skipped[q] = 0;
        dirty.clear();
        out.push_back(std::move(b));
    }
    return out;
}
} // namespace dqc
