#include "dqc/routing/cat_distribution.hpp"
#include <algorithm>

namespace dqc {
CatDistribution::CatDistribution(Machine& machine)
    : m(machine), copies(m.primary.size()), pending(m.primary.size()), owner(m.node.size(), none),
      last_use(m.node.size()), parent(m.device.size()), preference(m.device.size()), depth(m.device.size()),
      benefit(m.device.size()), wanted(m.device.size()), present(m.device.size()), room(m.device.size()) {
    if (m.device.links.empty()) {
        fallback_links.resize(m.device.size());
        for (Id n = 0; n < m.device.size(); ++n)
            for (Id j = 0; j < m.device.size(); ++j)
                if (n != j && m.device.step(n, j) == j)
                    fallback_links[n].push_back({j, m.device.dist(n, j)});
    }
}

void CatDistribution::prefer_nodes(std::span<const Id> nodes) {
    std::fill(preference.begin(), preference.end(), 0);
    for (Id n : nodes)
        ++preference.at(n);
    hinted = !nodes.empty();
}

Id CatDistribution::at(Id q, Id n) const {
    Id home = m.primary.at(q);
    if (m.node[home] == n)
        return home;
    for (Id slot : copies[q])
        if (m.node[slot] == n)
            return slot;
    return none;
}
void CatDistribution::touch(Id slot) {
    last_use[slot] = m.current_gate;
}
void CatDistribution::adopt_copy(Id q, Id slot) {
    copies[q].push_back(slot);
    owner[slot] = q;
    touch(slot);
}
void CatDistribution::drop(Id slot) {
    Id q = owner[slot];
    pending[q].push_back(m.measure_cat(slot));
    auto& family = copies[q];
    *std::find(family.begin(), family.end(), slot) = family.back();
    family.pop_back();
    owner[slot] = none;
}
bool CatDistribution::retire(Id q, Id n) {
    Id slot = at(q, n);
    if (slot == none || slot == m.primary[q])
        return false;
    drop(slot);
    return true;
}
bool CatDistribution::localize(Id q, Id n) {
    Id slot = at(q, n);
    if (slot == none)
        return false;
    Id from = m.primary[q];
    if (slot != m.primary[q]) {
        auto& family = copies[q];
        *std::find(family.begin(), family.end(), slot) = family.back();
        family.pop_back();
        owner[slot] = none;
        pending[q].push_back(m.measure_cat(m.primary[q]));
        m.primary[q] = slot;
    }
    close(q);
    m.trace_localize(q, from, slot);
    return true;
}
void CatDistribution::close(Id q) {
    auto& family = copies.at(q);
    while (!family.empty())
        drop(family.back());
    for (auto phase : pending[q])
        m.apply_phase(m.primary[q], phase);
    pending[q].clear();
}
void CatDistribution::close_all() {
    for (Id q = 0; q < copies.size(); ++q)
        close(q);
}

bool CatDistribution::reclaimable(Id slot, Id q, CatSpace policy, Id pinned) const {
    return policy == CatSpace::Reclaim && owner[slot] != none && owner[slot] != q && owner[slot] != pinned;
}
CatDistribution::Room CatDistribution::space_at(Id n, Id q, CatSpace policy, Id pinned) const {
    auto available = [&](Id s) { return m.status[s] == Slot::Empty || reclaimable(s, q, policy, pinned); };
    Id ports = 0;
    bool own_port = false;
    for (Id s : m.ports[n]) {
        ports += available(s);
        own_port |= owner[s] == q;
    }
    if (ports > 1)
        return {true, true, true};
    if (!ports && !own_port)
        return {false, false, false};
    bool storage = std::any_of(m.buffers[n].begin(), m.buffers[n].end(), available) ||
                   std::any_of(m.data[n].begin(), m.data[n].end(), available);
    return {ports != 0, ports != 0 && storage, ports != 0 || (own_port && storage)};
}
void CatDistribution::free_port(Id n, Id q, CatSpace policy, Id pinned) {
    if (m.spare_port(n) != none)
        return;
    Id movable = none, victim = none;
    auto oldest = [&](Id s) {
        if (reclaimable(s, q, policy, pinned) && (victim == none || last_use[s] < last_use[victim]))
            victim = s;
    };
    for (Id s : m.ports[n]) {
        oldest(s);
        if (owner[s] == q)
            movable = s;
    }
    if (movable == none)
        movable = victim;
    Id place = m.storage(n);
    if (place == none)
        place = m.clean_data(n);
    if (place == none && victim != none) {
        drop(victim);
        return;
    }
    if (place == none) {
        for (const auto* slots : {&m.buffers[n], &m.data[n]})
            for (Id s : *slots)
                oldest(s);
        if (victim != none) {
            drop(victim);
            place = victim;
        }
    }
    Id wire = owner[movable];
    m.swap_local(movable, place);
    auto& family = copies[wire];
    *std::find(family.begin(), family.end(), movable) = place;
    owner[movable] = none;
    owner[place] = wire;
    last_use[place] = last_use[movable];
}

Id CatDistribution::plan(Id q, std::span<const Id> destinations, CatSpace policy, Id pinned, bool all) {
    edges.clear();
    Id home = m.primary.at(q);
    std::fill(wanted.begin(), wanted.end(), 0);
    std::fill(present.begin(), present.end(), 0);
    Id remaining = 0, reached = none;
    for (Id n : destinations) {
        if (wanted.at(n))
            continue;
        if (at(q, n) != none) {
            reached = n;
            if (!all)
                return n;
        } else {
            wanted[n] = 1;
            ++remaining;
        }
    }
    if (!remaining)
        return reached;
    for (Id n = 0; n < room.size(); ++n)
        room[n] = space_at(n, q, policy, pinned);
    senders.clear();
    auto seed = [&](Id slot) {
        Id n = m.node[slot];
        if (present[n])
            return;
        present[n] = true;
        if (room[n].can_send)
            senders.push_back(slot);
    };
    seed(home);
    for (Id slot : copies[q])
        seed(slot);
    // Hop count is primary. Equidistant live members with earlier local
    // readiness seed the search first, followed by physical node order.
    std::sort(senders.begin(), senders.end(), [&](Id a, Id b) {
        return std::pair{m.ready_at(a), m.node[a]} < std::pair{m.ready_at(b), m.node[b]};
    });
    for (Id& s : senders)
        s = m.node[s];
    const auto& links = m.device.links.empty() ? fallback_links : m.device.links;
    while (remaining) {
        queue.assign(senders.begin(), senders.end());
        std::fill(parent.begin(), parent.end(), none);
        Id next = none;
        if (hinted) {
            // Finish each BFS layer before selecting a destination. For equal
            // Bell-link counts, retain the path that leaves copies at the most
            // useful future sites. No gates are reordered or executed early.
            std::fill(depth.begin(), depth.end(), none);
            std::fill(benefit.begin(), benefit.end(), 0);
            for (Id n : senders)
                depth[n] = 0;
            for (size_t i = 0; i < queue.size(); ++i) {
                Id n = queue[i];
                if (next != none && depth[n] >= depth[next])
                    break;
                for (auto link : links[n]) {
                    Id j = link.node;
                    if (present[j] || !room[j].can_receive)
                        continue;
                    Id hops = depth[n] + 1;
                    auto score = benefit[n] + preference[j];
                    if (hops > depth[j] || (hops == depth[j] && score <= benefit[j]))
                        continue;
                    bool fresh = depth[j] == none;
                    parent[j] = n;
                    depth[j] = hops;
                    benefit[j] = score;
                    if (wanted[j]) {
                        if (next == none || hops < depth[next] ||
                            (hops == depth[next] && score > benefit[next]))
                            next = j;
                    } else if (fresh && room[j].can_forward)
                        queue.push_back(j);
                }
            }
        } else {
            for (size_t i = 0; i < queue.size() && next == none; ++i) {
                Id n = queue[i];
                for (auto link : links[n]) {
                    Id j = link.node;
                    if (present[j] || parent[j] != none || !room[j].can_receive)
                        continue;
                    parent[j] = n;
                    if (wanted[j]) {
                        next = j;
                        break;
                    }
                    if (room[j].can_forward)
                        queue.push_back(j);
                }
            }
        }
        if (next == none) {
            edges.clear();
            return none;
        }
        chain.clear();
        for (Id n = next; !present[n]; n = parent[n])
            chain.push_back(n);
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            Id n = *it;
            edges.emplace_back(parent[n], n);
            present[n] = true;
            if (room[n].can_forward)
                senders.push_back(n);
        }
        if (!all)
            return next;
        reached = next;
        wanted[next] = 0;
        --remaining;
    }
    return reached;
}
void CatDistribution::emit(Id q, CatSpace policy, Id pinned) {
    for (auto [from, to] : edges) {
        free_port(from, q, policy, pinned);
        free_port(to, q, policy, pinned);
        Id source = at(q, from);
        touch(source);
        adopt_copy(q, m.share_neighbor(source, to, q));
    }
}
Id CatDistribution::distance(Id q, Id dst, CatSpace policy) {
    return distance_to_any(q, std::span(&dst, 1), policy);
}
Id CatDistribution::distance_to_any(Id q, std::span<const Id> dst, CatSpace policy, Id pinned) {
    return plan(q, dst, policy, pinned, false) == none ? none : Id(edges.size());
}
Id CatDistribution::extend(Id q, Id dst, CatSpace policy) {
    return extend_to_any(q, std::span(&dst, 1), policy);
}
Id CatDistribution::extend_to_any(Id q, std::span<const Id> destinations, CatSpace policy, Id pinned) {
    Id n = plan(q, destinations, policy, pinned, false);
    if (n == none)
        return none;
    emit(q, policy, pinned);
    return at(q, n);
}
bool CatDistribution::cover(Id q, std::span<const Id> dst, CatSpace policy) {
    if (dst.empty())
        return true;
    if (plan(q, dst, policy, none, true) == none)
        return false;
    emit(q, policy, none);
    return true;
}
} // namespace dqc
