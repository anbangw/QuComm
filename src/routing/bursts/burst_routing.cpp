#include "compiler/backend.hpp"
#include "dqc/routing/cat_distribution.hpp"
#include <algorithm>

namespace dqc {
void schedule_network_bursts(const Circuit& c, const Mapping& map, const std::vector<Block>& blocks,
                             Machine& m, bool fuse, decltype(&assign_burst) assignment) {
    struct Epoch {
        Scheme basis = Scheme::Local;
        std::uint64_t remote_cx = 0, pairs = 0;
    };
    CatDistribution cats(m);
    std::vector<Epoch> epochs(c.qubits);
    std::vector<Scheme> schemes;
    schemes.reserve(blocks.size());
    for (const auto& b : blocks)
        schemes.push_back(assignment(c, map, b));
    auto close = [&](Id q) {
        auto& e = epochs[q];
        if (e.basis == Scheme::Local)
            return;
        cats.close(q);
        if (e.basis == Scheme::CatX)
            m.local(Op::H, {m.primary[q]});
        if (e.pairs)
            m.metrics.peak_remote_cx_per_epr =
                std::max(m.metrics.peak_remote_cx_per_epr, double(e.remote_cx) / e.pairs);
        e = {};
    };
    auto flush = [&] {
        for (Id q = 0; q < c.qubits; ++q)
            close(q);
    };
    auto ordinary = [&](size_t start, size_t end) {
        flush();
        detail::schedule_burst_range(c, map, std::span(blocks).subspan(start, end - start), m, fuse,
                                     assignment);
    };
    m.adaptive_links = true;
    for (size_t i = 0; i < blocks.size();) {
        const auto& b = blocks[i];
        Scheme scheme = schemes[i];
        m.current_gate = b.gates.front();
        if (scheme == Scheme::Teleport) {
            size_t start = i++;
            while (i < blocks.size() && (schemes[i] == Scheme::Teleport || schemes[i] == Scheme::Local))
                ++i;
            ordinary(start, i);
            continue;
        }
        for (auto [q, mask] : b.access) {
            if (q == b.source && scheme != Scheme::Local && epochs[q].basis == scheme)
                continue;
            if (epochs[q].basis == Scheme::CatX || mask != unsigned(Axis::Z))
                close(q);
        }
        if (scheme == Scheme::Local) {
            for (Id id : b.gates)
                physical_gate(c, id, m);
            ++i;
            continue;
        }
        Id q = b.source, primary = m.primary[q];
        auto& e = epochs[q];
        if (e.basis != scheme) {
            close(q);
            e.basis = scheme;
            if (scheme == Scheme::CatX)
                m.local(Op::H, {primary});
        }
        auto before = m.metrics.epr();
        Id slot = cats.extend(q, b.peer, CatSpace::Reclaim);
        if (slot == none) {
            ordinary(i, i + 1);
            ++i;
            continue;
        }
        ++m.metrics.blocks;
        e.pairs += m.metrics.epr() - before;
        cats.touch(slot);
        if (scheme == Scheme::CatX)
            m.local(Op::H, {slot});
        m.primary[q] = slot;
        for (Id id : b.gates) {
            physical_gate(c, id, m);
            if (remote(c, c.gates[id], map))
                e.remote_cx += c.gates[id].cx_count;
        }
        m.primary[q] = primary;
        if (scheme == Scheme::CatX)
            m.local(Op::H, {slot});
        ++i;
    }
    flush();
}
} // namespace dqc
