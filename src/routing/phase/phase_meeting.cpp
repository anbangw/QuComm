#include "routing/phase/phase_meeting.hpp"
#include <algorithm>

namespace dqc::detail {
std::optional<PhaseMeeting> plan_phase_meetings(const Circuit& c, const Machine& m) {
    // A, B, C are consecutive groups of Hadamards at three different nodes.
    // Send A's controls to B just after H(A). While a future C control is
    // parked there it can serve both A--C and B--C before H(C).
    struct Group {
        Id node;
        std::vector<Id> wires;
    };
    std::vector<Group> groups;
    std::vector<Id> fence(c.qubits, none);
    for (Id i = 0; i < c.gates.size(); ++i) {
        const auto& g = c.gates[i];
        if (g.count != 1 || axis(g.op, 0, 1) == Axis::Z)
            continue;
        Id q = g.wire[0], node = m.node[m.primary[q]];
        if (g.op != Op::H || fence[q] != none)
            return std::nullopt;
        fence[q] = i;
        if (groups.empty() || groups.back().node != node)
            groups.push_back({node, {}});
        groups.back().wires.push_back(q);
    }
    if (groups.size() < 3)
        return std::nullopt;
    PhaseMeeting plan;
    plan.open_at.assign(c.qubits, none);
    plan.close_at.assign(c.qubits, none);
    std::vector<Id> window_of(c.qubits, none);
    for (size_t i = 0; i + 2 < groups.size(); ++i) {
        const auto& a = groups[i];
        const auto& b = groups[i + 1];
        const auto& cgroup = groups[i + 2];
        if (a.node == cgroup.node || !m.device.adjacent(a.node, b.node) ||
            !m.device.adjacent(cgroup.node, b.node) || m.spare_port(b.node) == none ||
            m.spare_port(cgroup.node) == none)
            continue;
        size_t room = m.free_count(b.node) - 1; // Keep one interface free for A's incoming stars.
        for (Id s : m.data[b.node])
            room += m.status[s] == Slot::Empty;
        if (!room)
            continue;
        Id win = Id(plan.windows.size());
        plan.windows.push_back({b.node, {}});
        auto& visitors = plan.windows.back().visitors;
        visitors.assign(cgroup.wires.begin(), cgroup.wires.begin() + std::min(room, cgroup.wires.size()));
        const std::span<const Id> members[] = {a.wires, b.wires, visitors};
        for (auto group : members)
            for (Id q : group)
                window_of[q] = win;
        plan.open_at[a.wires.front()] = win;
        plan.close_at[b.wires.back()] = win;
        i += 2;
    }
    if (plan.windows.empty())
        return std::nullopt;
    plan.after.resize(c.qubits);
    plan.moved.assign(c.gates.size(), false);
    for (Id i = 0; i < c.gates.size(); ++i) {
        const auto& g = c.gates[i];
        if (g.count != 2)
            continue;
        auto [a, b] = g.wire;
        if (window_of[a] == none || window_of[a] != window_of[b] ||
            m.node[m.primary[a]] == m.node[m.primary[b]])
            continue;
        if (fence[a] > fence[b])
            std::swap(a, b);
        if (fence[a] < i && i < fence[b]) {
            plan.after[a].push_back(i);
            plan.moved[i] = true;
        }
    }
    if (std::find(plan.moved.begin(), plan.moved.end(), true) == plan.moved.end())
        return std::nullopt;
    return plan;
}
} // namespace dqc::detail
