#include "dqc/simulation/simulation.hpp"
#include <algorithm>
#include <map>
#include <queue>
#include <set>
#include <tuple>

namespace dqc {
namespace {
Tick add(Tick a, Tick b) {
    return a + b;
}
using Interval = std::pair<Tick, Tick>;
Tick covered(std::vector<Interval> intervals) {
    std::sort(intervals.begin(), intervals.end());
    Tick total = 0, end = 0;
    for (auto [a, b] : intervals) {
        if (b > end)
            total = add(total, b - std::max(a, end));
        end = std::max(end, b);
    }
    return total;
}
} // namespace
CycleSimulation simulate_cycles(const Result& plan, CycleOptions options) {
    CycleSimulation run;
    run.options = options;
    run.compiled_period = plan.metrics.latency / plan.iterations;
    const Id count = Id(plan.events.size()), slots = Id(plan.slot_nodes.size());
    Id nodes = slots ? *std::max_element(plan.slot_nodes.begin(), plan.slot_nodes.end()) + 1 : 0;
    run.operations.resize(count);
    run.slots.resize(slots);
    std::vector<Id> last(slots, none), remaining(count), edge_for(count, none);
    std::vector<std::vector<Dependency>> next(count);
    std::vector<Tick> durations(count);
    std::map<std::pair<Id, Id>, Id> links;
    for (const auto& edge : plan.physical_links) {
        auto key = std::minmax(edge.from, edge.to);
        links[key] = Id(run.links.size());
        run.links.push_back({key.first, key.second});
    }
    for (Id id = 0; id < count; ++id) {
        const auto& event = plan.events[id];
        std::map<Id, Tick> deps;
        for (Id slot : event.wires) {
            if (last[slot] != none)
                deps[last[slot]] = 0;
            last[slot] = id;
        }
        if (event.condition != none) {
            deps[event.condition] = plan.trace_timing.bit;
        }
        for (auto [parent, lag] : deps) {
            run.operations[id].dependencies.push_back({parent, lag});
            next[parent].push_back({id, lag});
        }
        remaining[id] = Id(deps.size());
        durations[id] = event.end - event.start;
        if (event.op == "epr") {
            auto a = event.wires[0], b = event.wires[1];
            auto key = std::minmax(plan.slot_nodes[a], plan.slot_nodes[b]);
            edge_for[id] = links.at(key);
            ++run.epr_per_iteration;
            if (options.epr_cycles)
                durations[id] = options.epr_cycles;
        }
    }
    using Item = std::pair<Tick, Id>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> ready, finished;
    std::set<Item> waiting;
    std::vector<std::set<Id>> active_links(run.links.size()), active_nodes(nodes);
    std::vector<Tick> predecessor_end(count);
    for (Id id = 0; id < count; ++id)
        if (!remaining[id])
            ready.emplace(0, id);
    Tick cycle = 0;
    Id completed = 0;
    while (completed < count) {
        // Complete first, then start ready operations at this same cycle.
        while (!finished.empty() && finished.top().first == cycle) {
            Id id = finished.top().second;
            finished.pop();
            ++completed;
            if (edge_for[id] != none) {
                const auto& edge = run.links[edge_for[id]];
                active_links[edge_for[id]].erase(id);
                active_nodes[edge.from].erase(id);
                active_nodes[edge.to].erase(id);
            }
            for (auto [child, lag] : next[id]) {
                auto& child_op = run.operations[child];
                Tick due = add(cycle, lag);
                if (due > child_op.ready || child_op.critical_parent == none) {
                    child_op.ready = due;
                    child_op.critical_parent = id;
                }
                predecessor_end[child] = std::max(predecessor_end[child], cycle);
                if (!--remaining[child])
                    ready.emplace(child_op.ready, child);
            }
        }
        while (!ready.empty() && ready.top().first <= cycle) {
            waiting.insert(ready.top());
            ready.pop();
        }
        for (auto it = waiting.begin(); it != waiting.end();) {
            Id id = it->second;
            auto& op = run.operations[id];
            bool blocked = false;
            auto check = [&](const std::set<Id>& active, Id capacity, std::string resource) {
                if (!capacity || active.size() < capacity)
                    return;
                blocked = true;
                if (std::find(op.waiting_resources.begin(), op.waiting_resources.end(), resource) ==
                    op.waiting_resources.end())
                    op.waiting_resources.push_back(std::move(resource));
                for (Id parent : active)
                    if (std::find(op.blocking_events.begin(), op.blocking_events.end(), parent) ==
                        op.blocking_events.end())
                        op.blocking_events.push_back(parent);
            };
            if (edge_for[id] != none) {
                const auto& edge = run.links[edge_for[id]];
                check(active_links[edge_for[id]], options.link_channels,
                      "link:" + std::to_string(edge.from) + "-" + std::to_string(edge.to));
                for (Id node : {edge.from, edge.to})
                    check(active_nodes[node], options.node_emitters, "emitter:" + std::to_string(node));
            }
            if (blocked) {
                ++it;
                continue;
            }
            op.start = cycle;
            op.end = add(cycle, durations[id]);
            op.feedback_wait = op.ready - predecessor_end[id];
            run.feedback_cycles = add(run.feedback_cycles, op.feedback_wait);
            run.queue_cycles = add(run.queue_cycles, op.start - op.ready);
            if (op.start > op.ready)
                for (Id parent : op.blocking_events)
                    if (run.operations[parent].end == op.start) {
                        op.critical_parent = parent;
                        break;
                    }
            run.period = std::max(run.period, op.end);
            if (edge_for[id] != none) {
                auto index = edge_for[id];
                auto& edge = run.links[index];
                active_links[index].insert(id);
                active_nodes[edge.from].insert(id);
                active_nodes[edge.to].insert(id);
                edge.peak = std::max(edge.peak, Id(active_links[index].size()));
                ++edge.epr;
                edge.busy = add(edge.busy, durations[id]);
                edge.queued = add(edge.queued, op.start - op.ready);
            }
            finished.emplace(op.end, id);
            it = waiting.erase(it);
        }
        if (completed == count)
            break;
        Tick next_cycle = std::numeric_limits<Tick>::max();
        if (!finished.empty())
            next_cycle = finished.top().first;
        if (!ready.empty())
            next_cycle = std::min(next_cycle, ready.top().first);
        cycle = next_cycle;
    }
    run.total_cycles = run.period * plan.iterations;
    if (count) {
        Id end = Id(std::max_element(run.operations.begin(), run.operations.end(),
                                     [](const auto& a, const auto& b) { return a.end < b.end; }) -
                    run.operations.begin());
        for (Id id = end; id != none; id = run.operations[id].critical_parent) {
            auto& op = run.operations[id];
            op.critical = true;
            if (plan.events[id].op == "epr")
                run.critical_epr_cycles = add(run.critical_epr_cycles, op.end - op.start);
        }
    }
    auto point = [&](TracePoint at) {
        if (at.event == none)
            return Tick{0};
        return at.after ? run.operations[at.event].end : run.operations[at.event].start;
    };
    // A port can remain occupied between physical operations. Include busy-only
    // use (e.g. the empty destination of a SWAP) when computing utilization.
    std::vector<std::vector<std::tuple<Tick, size_t, bool>>> changes(slots);
    std::vector<std::vector<Interval>> busy(slots), resident(slots), edge_busy(run.links.size());
    std::vector<bool> initial(slots);
    for (Id slot : plan.initial_slots) {
        initial[slot] = true;
    }
    for (size_t i = 0; i < plan.execution.slots.size(); ++i) {
        const auto& change = plan.execution.slots[i];
        changes[change.slot].emplace_back(point(change.at), i, change.live);
    }
    for (Id id = 0; id < count; ++id) {
        const auto& op = run.operations[id];
        for (Id slot : plan.events[id].wires)
            busy[slot].emplace_back(op.start, op.end);
        if (edge_for[id] != none)
            edge_busy[edge_for[id]].emplace_back(op.start, op.end);
    }
    for (Id slot = 0; slot < slots; ++slot) {
        auto& list = changes[slot];
        std::sort(list.begin(), list.end());
        bool live = initial[slot];
        Tick begin = 0;
        for (auto [at, order, value] : list) {
            (void)order;
            if (live && at > begin) {
                resident[slot].emplace_back(begin, at);
                run.occupancy.push_back({slot, begin, at});
            }
            if (value)
                begin = at;
            live = value;
        }
        if (live && run.period > begin) {
            resident[slot].emplace_back(begin, run.period);
            run.occupancy.push_back({slot, begin, run.period});
        }
        if (live)
            run.final_live.push_back(slot);
        auto& usage = run.slots[slot];
        usage.busy = covered(busy[slot]);
        auto all = resident[slot];
        all.insert(all.end(), busy[slot].begin(), busy[slot].end());
        usage.occupied = covered(std::move(all));
        usage.held = usage.occupied - usage.busy;
        for (auto [a, b] : resident[slot])
            usage.longest_hold = std::max(usage.longest_hold, b - a);
    }
    for (Id i = 0; i < run.links.size(); ++i)
        run.links[i].active = covered(std::move(edge_busy[i]));
    for (const auto& move : plan.execution.moves) {
        Tick end = 0;
        for (Id id : move.completed)
            end = std::max(end, point({id, true}));
        run.moves.push_back({move.qubit, move.from, move.to, point({move.first_event, false}), end});
    }
    // State changes for distinct qubits may complete out of emission order.
    std::stable_sort(run.moves.begin(), run.moves.end(), [](auto a, auto b) { return a.end < b.end; });
    for (const auto& communication : plan.execution.communications) {
        Tick begin = std::numeric_limits<Tick>::max(), end = 0;
        for (Id id = communication.first_event; id <= communication.last_event; ++id) {
            begin = std::min(begin, run.operations[id].start);
            end = std::max(end, run.operations[id].end);
        }
        run.communications.push_back({begin, end});
    }
    return run;
}
} // namespace dqc
