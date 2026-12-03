#include "compiler/backend.hpp"
#include <algorithm>
#include <stdexcept>

namespace dqc {
namespace {
constexpr PassInfo catalog[] = {
    {Pass::Normalize, "normalize", Level::L1, "Exact local gate normalization"},
    {Pass::ControlRecovery, "control-recovery", Level::L1,
     "Recover controls from dependency-compatible gates"},
    {Pass::BooleanRecovery, "boolean-recovery", Level::L1,
     "Exact arbitrary-arity X/CX/MCX Boolean networks"},
    {Pass::PhaseRecovery, "phase-recovery", Level::L1, "Recover partial CX/rotation/uncompute structures"},
    {Pass::Commutation, "commutation", Level::L1, "Compare legal gate orders on complete schedules"},
    {Pass::Bursts, "bursts", Level::L1, "Burst schedule candidate"},
    {Pass::BurstAggregation, "burst-aggregation", Level::L1, "Merge dependency-compatible burst groups",
     Pass::Bursts},
    {Pass::BurstProtocol, "burst-protocol", Level::L2, "Assign Cat or teleportation to each burst",
     Pass::Bursts},
    {Pass::BurstFusion, "burst-fusion", Level::L3, "Align and fuse physical transfers across bursts",
     Pass::Bursts},
    {Pass::NetworkBursts, "network-bursts", Level::L2, "Reuse Cat members across graph-routed bursts",
     Pass::Bursts},
    {Pass::Collectives, "collectives", Level::L1, "Collective schedule candidate"},
    {Pass::CollectiveFusion, "collective-fusion", Level::L1, "Fuse gate groups by communication cost",
     Pass::Collectives},
    {Pass::CollectiveRouting, "collective-routing", Level::L2, "Choose collective roots and transfer paths",
     Pass::Collectives},
    {Pass::DiagonalOrder, "diagonal-order", Level::L2, "Order commuting diagonal interactions"},
    {Pass::Visits, "visits", Level::L2, "Lazy data visits with capacity-aware relocation"},
    {Pass::DiagonalFanout, "diagonal-fanout", Level::L2, "Route diagonal communication epochs"},
    {Pass::PhaseFanout, "phase-fanout", Level::L2, "Compare phase-star orientations and meeting sites"},
    {Pass::CatTree, "cat-tree", Level::L2, "Route fixed-data Cat trees"},
    {Pass::OpportunisticVisits, "opportunistic-visits", Level::L2,
     "Consume interactions along transfer paths"},
    {Pass::OpportunisticCats, "opportunistic-cats", Level::L2,
     "Consume interactions along Cat distribution trees"},
    {Pass::TransferReuse, "transfer-reuse", Level::L2,
     "Reuse predicates, resident copies and transfer waypoints", Pass::OpportunisticVisits},
    {Pass::ReactiveVisits, "reactive-visits", Level::L2, "Compare visits without lookahead", Pass::Visits},
    {Pass::FusionBuffers, "fusion-buffers", Level::L3, "Allocate buffers from collective demand"},
    {Pass::ParityBuffers, "predicate-buffers", Level::L3, "Allocate buffers for distributed predicates"},
    {Pass::RelayBuffers, "relay-buffers", Level::L3, "Reserve storage at single-interface relays"},
    {Pass::PackedBuffers, "packed-buffers", Level::L3, "Pack and prune visit buffers"},
    {Pass::ControlLayout, "control-layout", Level::L3, "Compare interaction-based control placement"},
    {Pass::CommunicationLayout, "communication-layout", Level::L3,
     "Compare communication epochs and relay layouts"},
    {Pass::GateCat, "gate-cat", Level::L1, "Elementary Cat schedule"},
    {Pass::GateTeleport, "gate-teleport", Level::L2, "Elementary teleportation schedule"},
    {Pass::GroupedControls, "grouped-controls", Level::L2,
     "Route native multi-control gates in mixed sequences", Pass::Bursts},
};
}
std::span<const PassInfo> pass_catalog() {
    return catalog;
}
const PassInfo& pass_info(Pass pass) {
    for (const auto& info : catalog)
        if (info.id == pass)
            return info;
    throw std::invalid_argument("unknown compiler pass");
}
std::optional<Pass> find_pass(std::string_view name) {
    for (const auto& info : catalog)
        if (info.name == name)
            return info.id;
    return {};
}
Pipeline::Pipeline(Level ceiling, std::string name) : ceiling_(ceiling), name_(std::move(name)) {
}
Pipeline::Pipeline(Level ceiling, std::initializer_list<Pass> passes, std::string name)
    : Pipeline(ceiling, std::move(name)) {
    for (auto pass : passes)
        enable(pass);
}
bool Pipeline::contains(Pass pass) const {
    return std::find(passes_.begin(), passes_.end(), pass) != passes_.end();
}
Pipeline& Pipeline::enable(Pass pass) {
    const auto& info = pass_info(pass);
    if (info.prerequisite)
        enable(*info.prerequisite);
    if (!contains(pass)) {
        passes_.push_back(pass);
        std::sort(passes_.begin(), passes_.end());
    }
    return *this;
}
Pipeline& Pipeline::disable(Pass pass) {
    std::erase(passes_, pass);
    for (const auto& info : catalog)
        if (info.prerequisite == pass)
            disable(info.id);
    for (auto& alternative : alternatives_)
        alternative.disable(pass);
    return *this;
}
Pipeline& Pipeline::compare(Pipeline alternative) {
    alternatives_.push_back(std::move(alternative));
    return *this;
}
Pipeline& Pipeline::clear_alternatives() {
    alternatives_.clear();
    return *this;
}
Pipeline compiler_pipeline(const Options& opt) {
    if (opt.pipeline) {
        return *opt.pipeline;
    }
    // Compatibility boundary only. Executors and optimizers never inspect Algorithm.
    Pipeline p;
    switch (opt.algorithm) {
    case Algorithm::AutoComm:
        p = autocomm_pipeline(opt.level.value_or(opt.autocomm.cat_only   ? Level::L1
                                                 : opt.autocomm.schedule ? Level::L3
                                                                         : Level::L2),
                              opt.autocomm);
        break;
    case Algorithm::QuComm:
        p = qucomm_pipeline(opt.level.value_or(!opt.qucomm.routing ? Level::L1
                                               : opt.qucomm.buffer ? Level::L3
                                                                   : Level::L2),
                            opt.qucomm);
        break;
    case Algorithm::GpCat:
        p = Pipeline(Level::L1, {Pass::GateCat}, "gp-cat");
        break;
    case Algorithm::GpTp:
        p = Pipeline(Level::L2, {Pass::GateTeleport}, "gp-tp");
        break;
    }
    if (!opt.fold)
        p.disable(Pass::Normalize).disable(Pass::PhaseRecovery);
    if (!opt.commutation || !opt.commutation_window)
        p.disable(Pass::Commutation);
    if (!opt.autocomm.schedule)
        p.disable(Pass::BurstFusion);
    if (opt.autocomm.cat_only)
        p.disable(Pass::BurstProtocol);
    if (!opt.diagonal_order)
        p.disable(Pass::DiagonalOrder).disable(Pass::PhaseFanout).disable(Pass::PhaseRecovery);
    if (!opt.passes.boolean_recovery)
        p.disable(Pass::BooleanRecovery);
    if (opt.grouped_controls)
        p.enable(Pass::GroupedControls);
    return p;
}
Objective detail::compiler_objective(const Options& opt) {
    if (opt.objective)
        return *opt.objective;
    if (opt.pipeline)
        return Objective::Epr;
    const bool latency =
        opt.algorithm == Algorithm::QuComm ? opt.qucomm.prefer_latency : opt.autocomm.prefer_latency;
    return latency ? Objective::Latency : Objective::Epr;
}
} // namespace dqc
