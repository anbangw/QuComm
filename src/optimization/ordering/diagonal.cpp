#include "dqc/routing/communication.hpp"
#include <algorithm>
#include <queue>
#include <unordered_map>

namespace dqc {
// Diagonal two-qubit layers admit either endpoint as the shared control.
// Keep each qubit's non-diagonal gates as fences; pick the largest ready
// qubit-to-node fanout between fences. This also exposes small tail partitions.
Circuit order_diagonal_fanouts(const Circuit& c, const Mapping& m) {
    for (const auto& g : c.gates)
        if (g.count > 2 || (g.count == 2 && axis(g.op, 1, 2) != Axis::Z) || g.op == Op::Barrier)
            return c;
    const Id n = Id(c.gates.size());
    std::vector<std::vector<Id>> successors(n), open(c.qubits);
    std::vector<Id> degree(n), fence(c.qubits, none);
    auto edge = [&](Id a, Id b) {
        if (a != none) {
            successors[a].push_back(b);
            ++degree[b];
        }
    };
    for (Id i = 0; i < n; ++i) {
        const auto& g = c.gates[i];
        for (Id q : c.args(g)) {
            if (g.count == 1 && axis(g.op, 0, 1) != Axis::Z) {
                if (open[q].empty())
                    edge(fence[q], i);
                for (Id previous : open[q])
                    edge(previous, i);
                open[q].clear();
                fence[q] = i;
            } else {
                edge(fence[q], i);
                open[q].push_back(i);
            }
        }
    }
    struct Group {
        std::vector<Id> ready;
        Id count = 0;
    };
    using Key = std::uint64_t;
    std::unordered_map<Key, Group> groups;
    std::priority_queue<std::pair<Id, Key>> priority;
    std::vector<Id> local_queue;
    std::vector<unsigned char> done(n);
    auto keys = [&](const Gate& g) {
        Id a = g.wire[0], b = g.wire[1];
        return std::array<Key, 2>{Key(a) << 32 | m[b], Key(b) << 32 | m[a]};
    };
    auto ready = [&](Id i) {
        const auto& g = c.gates[i];
        if (!remote(c, g, m)) {
            local_queue.push_back(i);
            return;
        }
        for (Key key : keys(g)) {
            auto& group = groups[key];
            group.ready.push_back(i);
            priority.emplace(++group.count, ~key);
        }
    };
    for (Id i = 0; i < n; ++i)
        if (!degree[i])
            ready(i);
    Circuit out(c.qubits);
    out.gates.reserve(n);
    out.readout = c.readout;
    out.classical_bits = c.classical_bits;
    auto consume = [&](Id i) {
        const auto& g = c.gates[i];
        done[i] = 1;
        out.add(g.op, c.args(g), g.angle);
        if (remote(c, g, m))
            for (auto key : keys(g)) {
                auto& group = groups[key];
                if (--group.count)
                    priority.emplace(group.count, ~key);
            }
        for (Id j : successors[i])
            if (--degree[j] == 0)
                ready(j);
    };
    size_t head = 0;
    Id previous = none;
    Id nodes = *std::max_element(m.begin(), m.end()) + 1;
    while (out.gates.size() < n) {
        while (head < local_queue.size())
            consume(local_queue[head++]);
        while (!priority.empty() && groups[~priority.top().second].count != priority.top().first)
            priority.pop();
        if (priority.empty())
            break;
        auto key = ~priority.top().second;
        if (previous != none) {
            Id most = 0;
            for (Id n = 0; n < nodes; ++n) {
                Key other = (Key(previous) << 32) | n;
                auto it = groups.find(other);
                if (it != groups.end() && it->second.count >= priority.top().first &&
                    it->second.count > most) {
                    most = it->second.count;
                    key = other;
                }
            }
        }
        if (key == ~priority.top().second)
            priority.pop();
        previous = Id(key >> 32);
        auto batch = std::move(groups[key].ready);
        groups[key].ready.clear();
        for (Id i : batch)
            if (!done[i])
                consume(i);
    }
    return out;
}
} // namespace dqc
