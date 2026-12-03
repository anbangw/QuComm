#include "dqc/hardware/hardware.hpp"
#include <algorithm>
#include <numeric>
#include <tuple>

namespace dqc {
Mapping extreme_exchange(const Circuit& c, const Device& d, Mapping map) {
    const Id real = c.qubits;
    std::vector<Id> used = d.buffers;
    for (Id n : map)
        ++used[n];
    // A vacant position in each node represents moves into its unused space.
    // Do not materialize every empty hardware slot.
    for (Id n = 0; n < d.size(); ++n)
        for (Id k = used[n]; k < d.data[n] && k - used[n] < real; ++k)
            map.push_back(n);
    const size_t n = map.size(), k = d.size();
    std::vector<std::int64_t> w(size_t(real) * real);
    for (const auto& g : c.gates)
        if (g.op != Op::Barrier) {
            auto qs = c.args(g);
            for (size_t a = 0; a < qs.size(); ++a)
                for (size_t b = a + 1; b < qs.size(); ++b) {
                    ++w[size_t(qs[a]) * real + qs[b]];
                    ++w[size_t(qs[b]) * real + qs[a]];
                }
        }
    auto weight = [&](size_t a, size_t b) -> std::int64_t {
        return a < real && b < real ? w[a * real + b] : 0;
    };
    for (;;) {
        auto trial = map;
        std::vector<bool> locked(n);
        std::vector<std::int64_t> affinity(n * k);
        for (Id a = 0; a < real; ++a)
            for (Id b = 0; b < real; ++b)
                affinity[a * k + map[b]] += weight(a, b);
        std::int64_t total = 0, best = 0;
        std::vector<std::pair<Id, Id>> swaps;
        size_t prefix = 0;
        for (size_t step = 0; step < n / 2; ++step) {
            std::int64_t gain = std::numeric_limits<std::int64_t>::min();
            Id x = none, y = none;
            for (Id a = 0; a < n; ++a)
                if (!locked[a])
                    for (Id b = a + 1; b < n; ++b)
                        if (!locked[b] && trial[a] != trial[b] && a < real) {
                            auto v = affinity[a * k + trial[b]] - affinity[a * k + trial[a]] +
                                     affinity[b * k + trial[a]] - affinity[b * k + trial[b]] -
                                     2 * weight(a, b);
                            if (v > gain) {
                                gain = v;
                                x = a;
                                y = b;
                            }
                        }
            if (x == none)
                break;
            for (Id a = 0; a < real; ++a) {
                auto delta = weight(a, y) - weight(a, x);
                affinity[a * k + trial[x]] += delta;
                affinity[a * k + trial[y]] -= delta;
            }
            locked[x] = locked[y] = true;
            std::swap(trial[x], trial[y]);
            swaps.emplace_back(x, y);
            total += gain;
            if (total > best) {
                best = total;
                prefix = swaps.size();
            }
        }
        if (!prefix)
            break;
        for (size_t i = 0; i < prefix; ++i) {
            auto [a, b] = swaps[i];
            std::swap(map[a], map[b]);
        }
    }
    map.resize(real);
    return map;
}
} // namespace dqc

namespace dqc {
Mapping label_partitions(const Circuit& c, const Device& d, Mapping map) {
    const Id k = d.size();
    if (k < 3)
        return map;
    std::vector<double> traffic(size_t(k) * k);
    for (auto& g : c.gates)
        if (g.count > 1 && g.op != Op::Barrier) {
            auto w = c.args(g);
            for (size_t i = 0; i < w.size(); ++i)
                for (size_t j = i + 1; j < w.size(); ++j) {
                    Id a = map[w[i]], b = map[w[j]];
                    if (a != b)
                        ++traffic[size_t(std::min(a, b)) * k + std::max(a, b)];
                }
        }
    std::vector<Id> order(k);
    std::iota(order.begin(), order.end(), 0);
    auto same = [&](Id a, Id b) {
        return d.data[a] == d.data[b] && d.ports[a] == d.ports[b] && d.buffers[a] == d.buffers[b];
    };
    auto score = [&](const auto& perm) {
        double sum = 0;
        for (Id a = 0; a < k; ++a)
            for (Id b = a + 1; b < k; ++b)
                sum += traffic[size_t(a) * k + b] * d.dist(perm[a], perm[b]);
        return sum;
    };
    auto best = order;
    double minimum = score(best);
    if (k <= 8) {
        do {
            bool valid = true;
            for (Id i = 0; i < k; ++i)
                valid &= same(i, order[i]);
            if (!valid)
                continue;
            double value = score(order);
            if (value < minimum) {
                minimum = value;
                best = order;
            }
        } while (std::next_permutation(order.begin(), order.end()));
    } else {
        do {
            order = best;
            for (Id a = 0; a < k; ++a)
                for (Id b = a + 1; b < k; ++b)
                    if (same(a, b)) {
                        std::swap(order[a], order[b]);
                        double v = score(order);
                        if (v < minimum) {
                            minimum = v;
                            best = order;
                        }
                        std::swap(order[a], order[b]);
                    }
        } while (order != best);
    }
    for (Id& n : map)
        n = best[n];
    return map;
}
} // namespace dqc

namespace dqc {
namespace {
// A degree-ordered breadth-first traversal keeps chains of decomposed
// arithmetic gates near each other before OEE refinement.
Mapping breadth_first_seed(const Circuit& c, const Mapping& initial) {
    const Id n = c.qubits;
    std::vector<std::vector<Id>> neighbors(n);
    for (const auto& g : c.gates)
        if (g.count > 1 && g.op != Op::Barrier) {
            auto w = c.args(g);
            for (size_t i = 0; i < w.size(); ++i)
                for (size_t j = i + 1; j < w.size(); ++j) {
                    neighbors[w[i]].push_back(w[j]);
                    neighbors[w[j]].push_back(w[i]);
                }
        }
    for (auto& row : neighbors) {
        std::sort(row.begin(), row.end());
        row.erase(std::unique(row.begin(), row.end()), row.end());
    }
    auto degree = [&](Id q) { return std::tuple{neighbors[q].empty(), neighbors[q].size(), q}; };
    for (auto& row : neighbors)
        std::sort(row.begin(), row.end(), [&](Id a, Id b) { return degree(a) < degree(b); });
    std::vector<Id> roots(n), order;
    std::iota(roots.begin(), roots.end(), 0);
    order.reserve(n);
    std::sort(roots.begin(), roots.end(), [&](Id a, Id b) { return degree(a) < degree(b); });
    std::vector<bool> seen(n);
    for (Id root : roots)
        if (!seen[root]) {
            size_t i = order.size();
            order.push_back(root);
            seen[root] = true;
            for (; i < order.size(); ++i)
                for (Id q : neighbors[order[i]])
                    if (!seen[q]) {
                        seen[q] = true;
                        order.push_back(q);
                    }
        }
    Mapping seed(n);
    for (Id i = 0; i < n; ++i)
        seed[order[i]] = initial[i];
    return seed;
}
} // namespace

Mapping breadth_first_exchange(const Circuit& c, const Device& d, Mapping initial) {
    return extreme_exchange(c, d, breadth_first_seed(c, initial));
}

// Keep both deterministic OEE starts for explicit multistart partitioning.
Mapping multistart_exchange(const Circuit& c, const Device& d, Mapping initial) {
    auto first = extreme_exchange(c, d, initial);
    auto seed = breadth_first_seed(c, initial);
    if (seed == initial)
        return first;
    auto second = extreme_exchange(c, d, std::move(seed));
    auto cut = [&](const Mapping& m) {
        std::uint64_t total = 0;
        for (const auto& g : c.gates)
            if (g.count > 1 && g.op != Op::Barrier) {
                auto w = c.args(g);
                for (size_t i = 0; i < w.size(); ++i)
                    for (size_t j = i + 1; j < w.size(); ++j)
                        total += m[w[i]] != m[w[j]];
            }
        return total;
    };
    return cut(second) < cut(first) ? std::move(second) : std::move(first);
}
} // namespace dqc
