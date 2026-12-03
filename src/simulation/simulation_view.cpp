#include "simulation/cycle_viewer.hpp"
#include "dqc/simulation/simulation.hpp"
#include <iomanip>
#include <ostream>

namespace dqc {
namespace {
void quote(std::ostream& out, std::string_view value) {
    out << '"';
    for (unsigned char c : value) {
        switch (c) {
        case '"':
            out << "\\\"";
            break;
        case '\\':
            out << "\\\\";
            break;
        case '\n':
            out << "\\n";
            break;
        case '\r':
            out << "\\r";
            break;
        case '\t':
            out << "\\t";
            break;
        case '<':
            out << "\\u003c";
            break; // Safe inside an HTML application/json element.
        default:
            if (c < 32)
                out << "\\u00" << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
            else
                out << c;
        }
    }
    out << '"';
}
template <class T> void array(std::ostream& out, const T& values) {
    out << '[';
    bool first = true;
    for (const auto& value : values) {
        if (!first)
            out << ',';
        first = false;
        out << value;
    }
    out << ']';
}
} // namespace
void write_simulation_json(std::ostream& out, const Result& plan, const CycleSimulation& run) {
    out << std::setprecision(17) << "{\"schema\":\"dqc-cycle-v1\",\"recipe\":";
    quote(out, plan.pipeline.name());
    out << ",\"router\":";
    quote(out, plan.router);
    out << ",\"buffer_plan\":";
    quote(out, plan.buffer_plan);
    out << ",\"angle_format\":\"" << angle_format << "\",\"angle_storage_bits\":" << angle_storage_bits
        << ",\"angle_significand_bits\":" << angle_significand_bits
        << ",\"level\":" << int(plan.pipeline.level())
        << ",\"tick_cx\":0.1,\"iterations\":" << plan.iterations << ",\"period\":" << run.period
        << ",\"total_cycles\":" << run.total_cycles << ",\"compiled_period\":" << run.compiled_period
        << ",\"epr_per_iteration\":" << run.epr_per_iteration << ",\"cat_epr\":" << plan.metrics.cat
        << ",\"tp_epr\":" << plan.metrics.tp << ",\"queue_cycles\":" << run.queue_cycles
        << ",\"feedback_cycles\":" << run.feedback_cycles
        << ",\"critical_epr_cycles\":" << run.critical_epr_cycles
        << ",\"settings\":{\"epr_cycles\":" << run.options.epr_cycles
        << ",\"default_epr_cycles\":" << plan.trace_timing.epr
        << ",\"link_channels\":" << run.options.link_channels
        << ",\"node_emitters\":" << run.options.node_emitters
        << ",\"feedback_cycles\":" << plan.trace_timing.bit << "},\"slot_nodes\":";
    array(out, plan.slot_nodes);
    out << ",\"slot_kinds\":";
    array(out, plan.slot_kinds);
    out << ",\"initial_slots\":";
    array(out, plan.initial_slots);
    out << ",\"final_slots\":";
    array(out, plan.final_slots);
    out << ",\"final_live\":";
    array(out, run.final_live);
    out << ",\"links\":[";
    for (size_t i = 0; i < run.links.size(); ++i) {
        if (i)
            out << ',';
        const auto& edge = run.links[i];
        out << "{\"from\":" << edge.from << ",\"to\":" << edge.to << ",\"epr\":" << edge.epr
            << ",\"busy\":" << edge.busy << ",\"active\":" << edge.active << ",\"queued\":" << edge.queued
            << ",\"peak\":" << edge.peak << '}';
    }
    out << "],\"slot_usage\":[";
    for (size_t i = 0; i < run.slots.size(); ++i) {
        if (i)
            out << ',';
        const auto& usage = run.slots[i];
        out << "{\"busy\":" << usage.busy << ",\"occupied\":" << usage.occupied
            << ",\"held\":" << usage.held << ",\"longest_hold\":" << usage.longest_hold << '}';
    }
    out << "],\"events\":[";
    for (size_t i = 0; i < plan.events.size(); ++i) {
        if (i)
            out << ',';
        const auto& event = plan.events[i];
        const auto& timing = run.operations[i];
        out << "{\"id\":" << i << ",\"op\":";
        quote(out, event.op);
        out << ",\"slots\":";
        array(out, event.wires);
        out << ",\"start\":" << timing.start << ",\"end\":" << timing.end << ",\"ready\":" << timing.ready
            << ",\"compiled_start\":" << event.start << ",\"compiled_end\":" << event.end
            << ",\"feedback_wait\":" << timing.feedback_wait << ",\"angle\":" << format_angle(event.angle)
            << ",\"critical\":" << (timing.critical ? "true" : "false") << ",\"dependencies\":[";
        for (size_t j = 0; j < timing.dependencies.size(); ++j) {
            if (j)
                out << ',';
            auto dep = timing.dependencies[j];
            out << '[' << dep.event << ',' << dep.lag << ']';
        }
        out << "],\"blockers\":";
        array(out, timing.blocking_events);
        out << ",\"wait_resources\":[";
        for (size_t j = 0; j < timing.waiting_resources.size(); ++j) {
            if (j)
                out << ',';
            quote(out, timing.waiting_resources[j]);
        }
        out << ']';
        if (timing.critical_parent != none)
            out << ",\"critical_parent\":" << timing.critical_parent;
        if (event.condition != none)
            out << ",\"condition\":" << event.condition;
        if (event.gate != none)
            out << ",\"ir_gate\":" << event.gate;
        if (event.classical_bit != none)
            out << ",\"classical_bit\":" << event.classical_bit;
        if (event.cat_wire != none)
            out << ",\"cat_wire\":" << event.cat_wire << ",\"cat_parent\":" << event.cat_parent
                << ",\"cat_member\":" << event.cat_member;
        if (event.op == "epr")
            out << ",\"protocol\":\"" << (event.cat_epr ? "cat" : "teleport") << '"';
        out << '}';
    }
    out << "],\"occupancy\":[";
    for (size_t i = 0; i < run.occupancy.size(); ++i) {
        if (i)
            out << ',';
        const auto& span = run.occupancy[i];
        out << '[' << span.slot << ',' << span.start << ',' << span.end << ']';
    }
    out << "],\"moves\":[";
    for (size_t i = 0; i < run.moves.size(); ++i) {
        if (i)
            out << ',';
        const auto& move = run.moves[i];
        out << "{\"qubit\":" << move.qubit << ",\"from\":" << move.from << ",\"to\":" << move.to
            << ",\"start\":" << move.start << ",\"end\":" << move.end << '}';
    }
    out << "],\"communications\":[";
    for (size_t i = 0; i < plan.execution.communications.size(); ++i) {
        if (i)
            out << ',';
        const auto& communication = plan.execution.communications[i];
        const auto& span = run.communications[i];
        out << "{\"kind\":";
        quote(out, communication.kind);
        out << ",\"first_event\":" << communication.first_event
            << ",\"last_event\":" << communication.last_event << ",\"start\":" << span.start
            << ",\"end\":" << span.end << ",\"path\":";
        array(out, communication.path);
        out << ",\"sources\":";
        array(out, communication.sources);
        out << ",\"targets\":";
        array(out, communication.targets);
        out << ",\"logical\":";
        array(out, communication.logical);
        out << '}';
    }
    out << "]}";
}
void write_simulation_html(std::ostream& out, const Result& plan, const CycleSimulation& run) {
    for (auto part : detail::cycle_viewer_head)
        out << part;
    write_simulation_json(out, plan, run);
    for (auto part : detail::cycle_viewer_tail)
        out << part;
}
} // namespace dqc
