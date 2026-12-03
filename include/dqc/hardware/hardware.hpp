#pragma once
#include "dqc/core/ir.hpp"
#include <string>

namespace dqc {
struct Device {
    struct Link {
        Id node;
        double weight;
    };
    struct Edge {
        Id from, to;
        double weight = 1;
        std::uint64_t epr_ticks = 0; // Zero inherits Timing::epr.
    };
    struct LinkTiming {
        Id node;
        std::uint64_t ticks;
    };
    std::vector<Id> data, ports, buffers;
    std::vector<double> distances;
    std::vector<Id> next;
    std::vector<std::vector<Link>> links;
    std::vector<std::vector<LinkTiming>> link_timings; // Only calibrated physical edges.
    Id size() const {
        return Id(data.size());
    }
    double dist(Id a, Id b) const {
        return distances[size_t(a) * size() + b];
    }
    Id step(Id a, Id b) const {
        return next[size_t(a) * size() + b];
    }
    double link_weight(Id a, Id b) const; // Zero if the physical edge is absent.
    bool adjacent(Id a, Id b) const {
        return link_weight(a, b) > 0;
    }
    std::uint64_t epr_duration(Id a, Id b, std::uint64_t fallback) const {
        if (!link_timings.empty())
            for (auto link : link_timings[a])
                if (link.node == b)
                    return link.ticks;
        return fallback;
    }
    static Device network(std::vector<Id> data, std::vector<Id> ports, std::string_view topology,
                          Id columns = 0);
    // Positive undirected edge weights. Zero entries (off diagonal) mean no link.
    static Device graph(std::vector<Id> data, std::vector<Id> ports, std::span<const double> adjacency);
    static Device from_edges(std::vector<Id> data, std::vector<Id> ports, std::span<const Edge>);
};
using Mapping = std::vector<Id>;
Mapping contiguous(Id qubits, const Device&);
Mapping extreme_exchange(const Circuit&, const Device&, Mapping initial);
Mapping breadth_first_exchange(const Circuit&, const Device&, Mapping initial);
Mapping multistart_exchange(const Circuit&, const Device&, Mapping);
Mapping label_partitions(const Circuit&, const Device&, Mapping);
bool remote(const Circuit&, const Gate&, const Mapping&);
} // namespace dqc
