#include "dqc/optimization/communication_layout.hpp"
#include <algorithm>
#include <numeric>
#include <tuple>
#include <unordered_map>

namespace dqc {
namespace {
struct Edge {
    Id a, b;
    std::int64_t weight;
};
struct EpochEdge {
    Id a = none, b = none;
    std::int64_t weight = 0;
};

// A repeat between the same wires in one compatible basis epoch can use the
// same Cat member. Wide predicates use a linear-size control-to-target proxy;
// exact predicate aggregation is left to the complete routing comparison.
std::vector<Edge> traffic(const Circuit& c) {
    std::vector<Id> epoch(c.qubits);
    std::vector<Axis> basis(c.qubits, Axis::Other);
    std::unordered_map<std::uint64_t, EpochEdge> pairs;
    for (const auto& gate : c.gates) {
        const auto wires = c.args(gate);
        for (Id i = 0; i < wires.size(); ++i) {
            Id q = wires[i];
            Axis next = axis(gate.op, i, gate.count);
            if (next == Axis::Other || basis[q] != next)
                ++epoch[q];
            basis[q] = next;
        }
        if (gate.op == Op::Barrier || wires.size() < 2)
            continue;
        for (Id a : wires.first(wires.size() - 1)) {
            Id b = wires.back();
            if (a > b)
                std::swap(a, b);
            auto& edge = pairs[(std::uint64_t(a) << 32) | b];
            if (edge.a != epoch[a] || edge.b != epoch[b]) {
                edge.a = epoch[a];
                edge.b = epoch[b];
                ++edge.weight;
            }
        }
    }
    std::vector<Edge> edges;
    edges.reserve(pairs.size());
    for (auto [key, value] : pairs)
        edges.push_back({Id(key >> 32), Id(key), value.weight});
    std::sort(edges.begin(), edges.end(),
              [](const Edge& a, const Edge& b) { return std::pair{a.a, a.b} < std::pair{b.a, b.b}; });
    return edges;
}

struct Topology {
    Id nodes;
    std::vector<Id> hop, next;
    explicit Topology(const Device& d)
        : nodes(d.size()), hop(size_t(nodes) * nodes, none), next(size_t(nodes) * nodes, none) {
        std::vector<std::vector<Id>> links(nodes);
        for (Id n = 0; n < nodes; ++n) {
            if (d.links.empty()) {
                for (Id j = 0; j < nodes; ++j)
                    if (n != j && d.adjacent(n, j))
                        links[n].push_back(j);
            } else
                for (auto edge : d.links[n])
                    links[n].push_back(edge.node);
            std::sort(links[n].begin(), links[n].end());
        }
        std::vector<Id> queue;
        for (Id root = 0; root < nodes; ++root) {
            queue.assign(1, root);
            hop[size_t(root) * nodes + root] = 0;
            next[size_t(root) * nodes + root] = root;
            for (size_t i = 0; i < queue.size(); ++i) {
                Id n = queue[i];
                for (Id j : links[n]) {
                    auto at = size_t(root) * nodes + j;
                    if (hop[at] != none)
                        continue;
                    hop[at] = distance(root, n) + 1;
                    next[at] = n == root ? j : next[size_t(root) * nodes + n];
                    queue.push_back(j);
                }
            }
        }
    }
    Id distance(Id a, Id b) const {
        return hop[size_t(a) * nodes + b];
    }
};

// All node costs are cached. Moving one wire updates only its sparse neighbors,
// rather than rescanning the circuit for each proposed exchange.
class Search {
    const Device& d;
    const Topology& topology;
    std::vector<std::vector<std::pair<Id, std::int64_t>>> neighbors;
    std::vector<std::int64_t> costs;
    std::vector<Id> used;
    std::int64_t cost(Id q, Id node) const {
        return costs[size_t(q) * d.size() + node];
    }
    void move(Id q, Id to) {
        Id from = layout.placement[q];
        for (auto [peer, weight] : neighbors[q])
            for (Id n = 0; n < d.size(); ++n)
                costs[size_t(peer) * d.size() + n] +=
                    weight * (std::int64_t(topology.distance(n, to)) - topology.distance(n, from));
        --used[from];
        ++used[to];
        layout.placement[q] = to;
    }
    std::int64_t weight(Id a, Id b) const {
        const auto& row = neighbors[a];
        auto it =
            std::lower_bound(row.begin(), row.end(), b, [](auto entry, Id id) { return entry.first < id; });
        return it != row.end() && it->first == b ? it->second : 0;
    }

  public:
    CommunicationLayout layout;
    Search(const Device& device, const Topology& graph, std::span<const Edge> edges,
           CommunicationLayout initial)
        : d(device), topology(graph), neighbors(initial.placement.size()),
          costs(initial.placement.size() * d.size()), used(initial.buffers), layout(std::move(initial)) {
        for (Id n : layout.placement)
            ++used[n];
        for (const auto& edge : edges) {
            neighbors[edge.a].emplace_back(edge.b, edge.weight);
            neighbors[edge.b].emplace_back(edge.a, edge.weight);
        }
        for (Id q = 0; q < neighbors.size(); ++q) {
            auto& row = neighbors[q];
            std::sort(row.begin(), row.end());
            for (auto [peer, weight] : row)
                for (Id n = 0; n < d.size(); ++n)
                    costs[size_t(q) * d.size() + n] +=
                        weight * topology.distance(n, layout.placement[peer]);
        }
    }
    void improve(Id steps, bool escape = false) {
        struct Change {
            Id q, r, from, to;
        };
        std::vector<Change> changes;
        std::vector<bool> locked(layout.placement.size());
        std::int64_t total = 0, prefix_gain = 0;
        size_t prefix = 0;
        std::uint64_t examined = 0;
        for (Id step = 0; step < steps && examined < 8000000; ++step) {
            std::int64_t best = escape ? std::numeric_limits<std::int64_t>::min() : 0;
            Id first = none, second = none, destination = none;
            for (Id q = 0; q < layout.placement.size(); ++q) {
                if (locked[q])
                    continue;
                Id from = layout.placement[q];
                for (Id n = 0; n < d.size(); ++n)
                    if (n != from && used[n] < d.data[n]) {
                        auto gain = cost(q, from) - cost(q, n);
                        if (gain > best) {
                            best = gain;
                            first = q;
                            second = none;
                            destination = n;
                        }
                    }
                for (Id r = q + 1; r < layout.placement.size(); ++r) {
                    ++examined;
                    Id to = layout.placement[r];
                    if (locked[r] || from == to)
                        continue;
                    auto gain = cost(q, from) - cost(q, to) + cost(r, to) - cost(r, from);
                    if (gain <= best)
                        continue;
                    gain -= 2 * weight(q, r) * topology.distance(from, to);
                    if (gain > best) {
                        best = gain;
                        first = q;
                        second = r;
                        destination = to;
                    }
                }
            }
            if (first == none)
                break;
            Id from = layout.placement[first];
            move(first, destination);
            if (second != none)
                move(second, from);
            if (escape) {
                locked[first] = true;
                if (second != none)
                    locked[second] = true;
                changes.push_back({first, second, from, destination});
                total += best;
                if (total > prefix_gain) {
                    prefix_gain = total;
                    prefix = changes.size();
                }
            }
        }
        // A neutral or losing exchange can open a profitable following move.
        // Retain only the best positive prefix and undo every speculative suffix.
        for (size_t i = changes.size(); i > prefix; --i) {
            auto [q, r, from, to] = changes[i - 1];
            move(q, from);
            if (r != none)
                move(r, to);
        }
    }
    bool reserve(Id node) {
        if (layout.buffers[node] + 1 >= d.data[node])
            return false;
        if (used[node] == d.data[node]) {
            auto best = std::tuple{std::numeric_limits<std::int64_t>::max(), none, none, none};
            for (Id q = 0; q < layout.placement.size(); ++q)
                if (layout.placement[q] == node)
                    for (Id n = 0; n < d.size(); ++n)
                        if (used[n] < d.data[n]) {
                            auto rank =
                                std::tuple{cost(q, n) - cost(q, node), topology.distance(node, n), q, n};
                            best = std::min(best, rank);
                        }
            auto [increase, distance, q, n] = best;
            (void)increase;
            (void)distance;
            if (q == none)
                return false;
            move(q, n);
        }
        ++used[node];
        ++layout.buffers[node];
        return true;
    }
};
} // namespace

std::vector<CommunicationLayout> communication_layouts(const Circuit& c, const Device& d,
                                                       const Mapping& initial) {
    if (c.qubits < 2 || d.size() < 2)
        return {};
    auto edges = traffic(c);
    if (edges.empty())
        return {};
    Topology topology(d);
    if (std::find(topology.hop.begin(), topology.hop.end(), none) != topology.hop.end())
        return {};
    Search search(d, topology, edges, {initial, d.buffers});
    // Uniform complete interaction graphs are invariant under exchanges of
    // resident wires.
    bool uniform_complete = edges.size() == size_t(c.qubits) * (c.qubits - 1) / 2 &&
                            std::all_of(edges.begin(), edges.end(),
                                        [&](const Edge& e) { return e.weight == edges.front().weight; });
    if (!uniform_complete)
        search.improve(32);
    std::vector<CommunicationLayout> result;
    auto append = [&](const CommunicationLayout& candidate) {
        if (candidate.placement == initial && candidate.buffers == d.buffers)
            return;
        for (const auto& existing : result)
            if (existing.placement == candidate.placement && existing.buffers == candidate.buffers)
                return;
        result.push_back(candidate);
    };
    append(search.layout);
    // Preserve the greedy placement and its buffer candidates. Refinement is
    // independent: a better static estimate need not produce a better route.
    Search refined = search;
    if (!uniform_complete)
        refined.improve(32, true);
    const auto capacity = std::accumulate(d.data.begin(), d.data.end(), std::uint64_t{}) -
                          std::accumulate(d.buffers.begin(), d.buffers.end(), std::uint64_t{});
    if (capacity == c.qubits) {
        append(refined.layout);
        return result;
    }

    std::vector<std::int64_t> transit(d.size());
    for (const auto& edge : edges) {
        Id a = search.layout.placement[edge.a], b = search.layout.placement[edge.b];
        for (Id n = a; n != b;) {
            n = topology.next[size_t(n) * d.size() + b];
            if (n != b)
                transit[n] += edge.weight;
        }
    }
    std::vector<Id> relays(d.size());
    std::iota(relays.begin(), relays.end(), 0);
    std::stable_sort(relays.begin(), relays.end(),
                     [&](Id a, Id b) { return transit[a] * d.ports[b] > transit[b] * d.ports[a]; });
    Id added = 0;
    for (Id n : relays) {
        if (!transit[n] || d.ports[n] >= 3 || search.layout.buffers[n] >= 2)
            continue;
        if (!search.reserve(n))
            continue;
        ++added;
        if (!uniform_complete)
            search.improve(8);
        if (added == 1)
            append(search.layout);
        if (added == 4)
            break;
    }
    if (added > 1)
        append(search.layout);
    append(refined.layout);
    return result;
}
} // namespace dqc
