#include "dqc/io/io.hpp"
#include <iomanip>
#include <ostream>

namespace dqc {
namespace {
void array(std::ostream& out, std::span<const Id> list) {
    out << '[';
    bool first = true;
    for (Id i : list) {
        if (!first)
            out << ',';
        out << i;
        first = false;
    }
    out << ']';
}
} // namespace
void write_trace(std::ostream& out, const Result& r) {
    out << std::setprecision(17) << "{\"type\":\"layout\",\"schema_version\":2,\"angle_format\":\""
        << angle_format << "\",\"angle_storage_bits\":" << angle_storage_bits
        << ",\"angle_significand_bits\":" << angle_significand_bits << ",\"tick_cx\":0.1,\"slot_nodes\":";
    array(out, r.slot_nodes);
    out << ",\"slot_kinds\":";
    array(out, r.slot_kinds);
    out << ",\"feedback_ticks\":" << r.trace_timing.bit;
    out << ",\"logical_in\":";
    array(out, r.initial_slots);
    out << ",\"logical_out\":";
    array(out, r.final_slots);
    out << ",\"iterations\":" << r.iterations << ",\"period_ticks\":" << r.metrics.latency / r.iterations << "}\n";
    for (size_t i = 0; i < r.events.size(); ++i) {
        const auto& e = r.events[i];
        out << "{\"id\":" << i << ",\"op\":\"" << e.op << "\",\"slots\":";
        array(out, e.wires);
        out << ",\"start\":" << e.start << ",\"end\":" << e.end;
        if (e.op == "epr")
            out << ",\"protocol\":\"" << (e.cat_epr ? "cat" : "teleport") << '"';
        if (e.condition != none)
            out << ",\"condition\":" << e.condition;
        if (e.cat_wire != none)
            out << ",\"cat_wire\":" << e.cat_wire << ",\"cat_parent_slot\":" << e.cat_parent
                << ",\"cat_member_slot\":" << e.cat_member;
        if (e.classical_bit != none)
            out << ",\"classical_bit\":" << e.classical_bit;
        if (e.gate != none)
            out << ",\"ir_gate\":" << e.gate;
        if (e.angle != 0)
            out << ",\"angle\":" << format_angle(e.angle);
        out << "}\n";
    }
}
} // namespace dqc
