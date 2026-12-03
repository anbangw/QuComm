#pragma once
#include "dqc/compiler/compilation.hpp"
#include <iosfwd>

namespace dqc {
struct CycleOptions {
    Tick epr_cycles = 0;  // Inherit each compiled physical link's duration when zero.
    Id link_channels = 1; // Zero: unlimited, reproducing the compiler's timing model.
    Id node_emitters = 0; // Optional shared EPR preparation capacity at each node.
};
struct Dependency {
    Id event;
    Tick lag = 0;
};
struct ScheduledOperation {
    Tick ready = 0, start = 0, end = 0, feedback_wait = 0;
    Id critical_parent = none;
    std::vector<Dependency> dependencies;
    std::vector<Id> blocking_events;
    std::vector<std::string> waiting_resources;
    bool critical = false;
};
struct OccupancySpan {
    Id slot;
    Tick start, end;
};
struct TimedMove {
    Id qubit, from, to;
    Tick start, end;
};
struct CommunicationSpan {
    Tick start, end;
};
struct SlotUsage {
    Tick busy = 0, occupied = 0, held = 0, longest_hold = 0;
};
struct LinkUsage {
    Id from, to;
    std::uint64_t epr = 0;
    Tick busy = 0, active = 0, queued = 0;
    Id peak = 0;
};
struct CycleSimulation {
    CycleOptions options;
    Tick period = 0, total_cycles = 0, compiled_period = 0;
    Tick queue_cycles = 0, feedback_cycles = 0, critical_epr_cycles = 0;
    std::uint64_t epr_per_iteration = 0;
    std::vector<ScheduledOperation> operations;
    std::vector<OccupancySpan> occupancy;
    std::vector<TimedMove> moves;
    std::vector<CommunicationSpan> communications;
    std::vector<SlotUsage> slots;
    std::vector<LinkUsage> links;
    std::vector<Id> final_live;
};
// Replays a fixed physical plan. No gate rewriting, rerouting or random failures.
// Integer event scheduling preserves slot, barrier and classical dependencies.
CycleSimulation simulate_cycles(const Result&, CycleOptions = {});
void write_simulation_json(std::ostream&, const Result&, const CycleSimulation&);
void write_simulation_html(std::ostream&, const Result&, const CycleSimulation&);
} // namespace dqc
