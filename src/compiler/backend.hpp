#pragma once
#include "dqc/compiler/compiler.hpp"
#include <stdexcept>
namespace dqc::detail {
Objective compiler_objective(const Options&);
inline bool enabled(const Options& opt, Pass pass) {
    return opt.pipeline->contains(pass);
}
inline bool latency_first(const Options& opt) {
    return opt.objective == Objective::Latency;
}
inline bool buffer_search(const Options& opt) {
    return enabled(opt, Pass::FusionBuffers) || enabled(opt, Pass::ParityBuffers) ||
           enabled(opt, Pass::RelayBuffers) || enabled(opt, Pass::PackedBuffers);
}
inline void disable_layout_search(Options& opt) {
    for (auto pass : {Pass::FusionBuffers, Pass::ParityBuffers, Pass::RelayBuffers, Pass::PackedBuffers,
                      Pass::ControlLayout, Pass::CommunicationLayout})
        opt.pipeline->disable(pass);
}
struct NoFeasibleSchedule : std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};
inline bool prefer_schedule(const Metrics& a, const Metrics& b, bool latency_first) {
    if (latency_first)
        return std::pair{a.latency, a.epr()} < std::pair{b.latency, b.epr()};
    return std::pair{a.epr(), a.latency} < std::pair{b.epr(), b.latency};
}
void schedule_burst_range(const Circuit&, const Mapping&, std::span<const Block>, Machine&, bool fuse,
                          decltype(&assign_burst));
void predicate_x(Machine&, std::span<const Id> controls, Id target);
bool only_diagonal_interactions(const Circuit&);
bool phase_fanout_enabled(const Options&);
bool route_cat_phase_stars(const Circuit&, Machine&, PhaseFanout);
Result finish_schedule(const Circuit&, Machine&, const Mapping&, const Options&);
Result commuting_candidate(const Circuit& raw, const Circuit& normalized, const Device&, const Options&,
                           Result);
Result compile_routes(const Circuit& raw, const Circuit& normalized, const Device&, const Mapping&,
                      const Options&);
Result compile_bursts(const Circuit&, const Device&, const Mapping&, const Options&);
Result compile_base_routes(const Circuit&, const Device&, const Mapping&, const Options&);
} // namespace dqc::detail
