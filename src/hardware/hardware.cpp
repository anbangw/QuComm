#include "dqc/hardware/hardware.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <queue>

namespace dqc {
namespace {
Device empty_graph(std::vector<Id> data, std::vector<Id> ports) {
    size_t n = data.size();
    Device d;
    d.data = std::move(data);
    d.ports = std::move(ports);
    d.buffers.resize(n);
    d.links.resize(n);
    return d;
}
void connect(Device& d, Id a, Id b, double weight = 1, std::uint64_t ticks = 0) {
    d.links[a].push_back({b, weight});
    d.links[b].push_back({a, weight});
    if (ticks) {
        if (d.link_timings.empty())
            d.link_timings.resize(d.size());
        d.link_timings[a].push_back({b, ticks});
        d.link_timings[b].push_back({a, ticks});
    }
}
void build_routes(Device& d) {
    const size_t n = d.size();
    d.distances.assign(n * n, INFINITY);
    d.next.assign(n * n, none);
    size_t edges = 0;
    bool unit = true;
    for (Id i = 0; i < n; ++i) {
        auto& links = d.links[i];
        std::sort(links.begin(), links.end(), [](auto a, auto b) { return a.node < b.node; });
        d.distances[i * n + i] = 0;
        d.next[i * n + i] = i;
        for (auto [j, weight] : links) {
            d.distances[i * n + j] = weight;
            d.next[i * n + j] = j;
            unit &= weight == 1;
        }
        edges += links.size();
    }
    if (unit && edges == n * (n - 1))
        return;
    if (n <= 64 || edges > n * n / 4) {
        // Preserve the reference tie order on small devices.
        for (Id k = 0; k < n; ++k)
            for (Id i = 0; i < n; ++i)
                for (Id j = 0; j < n; ++j) {
                    double v = d.dist(i, k) + d.dist(k, j);
                    if (v < d.dist(i, j)) {
                        d.distances[i * n + j] = v;
                        d.next[i * n + j] = d.step(i, k);
                    }
                }
    } else {
        // Compute each destination's next-hop tree on the actual sparse fabric.
        using Entry = std::pair<double, Id>;
        for (Id dst = 0; dst < n; ++dst) {
            std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
            for (auto [j, weight] : d.links[dst])
                queue.emplace(weight, j);
            while (!queue.empty()) {
                auto [cost, here] = queue.top();
                queue.pop();
                if (cost > d.dist(here, dst))
                    continue;
                for (auto [j, weight] : d.links[here]) {
                    double candidate = cost + weight;
                    if (candidate < d.dist(j, dst)) {
                        d.distances[size_t(j) * n + dst] = candidate;
                        d.next[size_t(j) * n + dst] = here;
                        queue.emplace(candidate, j);
                    }
                }
            }
        }
    }
}
} // namespace
double Device::link_weight(Id a, Id b) const {
    if (a == b)
        return 0;
    if (links.empty())
        return step(a, b) == b ? dist(a, b) : 0;
    // External devices can supply unsorted adjacency lists.
    for (auto link : links[a])
        if (link.node == b)
            return link.weight;
    return 0;
}
Device Device::from_edges(std::vector<Id> data, std::vector<Id> ports, std::span<const Edge> edges) {
    auto d = empty_graph(std::move(data), std::move(ports));
    for (auto e : edges)
        connect(d, e.from, e.to, e.weight, e.epr_ticks);
    build_routes(d);
    return d;
}
Device Device::graph(std::vector<Id> data, std::vector<Id> ports, std::span<const double> edges) {
    auto d = empty_graph(std::move(data), std::move(ports));
    const size_t n = d.size();
    for (Id i = 0; i < n; ++i)
        for (Id j = i; j < n; ++j) {
            double w = edges[i * n + j];
            if (i != j && w > 0)
                connect(d, i, j, w);
        }
    build_routes(d);
    return d;
}
Device Device::network(std::vector<Id> data, std::vector<Id> ports, std::string_view topology, Id columns) {
    auto d = empty_graph(std::move(data), std::move(ports));
    const Id n = d.size();
    if (!columns) {
        Id rows = Id(std::sqrt(n));
        if (topology == "torus")
            while (n % rows)
                --rows;
        columns =
            ((rows > 1 || topology == "torus") && n % rows == 0) ? n / rows : Id(std::ceil(std::sqrt(n)));
    }
    for (Id i = 0; i < n; ++i) {
        if (topology == "full") {
            for (Id j = i + 1; j < n; ++j)
                connect(d, i, j);
        } else if (topology == "tree" || topology == "star") {
            if (i)
                connect(d, i, topology == "tree" ? (i - 1) / 2 : 0);
        } else if (topology == "line" || topology == "ring") {
            if (i)
                connect(d, i - 1, i);
            if (topology == "ring" && i == n - 1 && n > 2)
                connect(d, i, 0);
        } else if (topology == "mesh" || topology == "torus") {
            if (i % columns)
                connect(d, i - 1, i);
            if (i >= columns)
                connect(d, i - columns, i);
            if (topology == "torus") {
                if (columns > 2 && i % columns == columns - 1)
                    connect(d, i, i - columns + 1);
                if (n / columns > 2 && i >= n - columns)
                    connect(d, i, i % columns);
            }
        }
    }
    build_routes(d);
    return d;
}
Mapping contiguous(Id qubits, const Device& d) {
    Mapping m;
    m.reserve(qubits);
    for (Id n = 0; n < d.size() && m.size() < qubits; ++n)
        m.insert(m.end(), std::min<size_t>(qubits - m.size(), d.data[n] - d.buffers[n]), n);
    return m;
}
bool remote(const Circuit& c, const Gate& g, const Mapping& m) {
    if (g.op == Op::Barrier)
        return false;
    for (Id q : c.args(g))
        if (m[q] != m[g.wire[0]])
            return true;
    return false;
}
} // namespace dqc
