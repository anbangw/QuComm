#include "dqc/compiler/qucomm.hpp"

namespace dqc {
Pipeline qucomm_pipeline(Level level) {
    CommunicationOptions options;
    options.autocomm_fallback = false;
    auto pipeline = qucomm_pipeline(level, options);
    pipeline.compare(autocomm_pipeline(level));
    return pipeline;
}
Result compile_qucomm(const Circuit& circuit, Device device, Mapping map, const CompileOptions& opt) {
    return compile_pipeline(circuit, std::move(device), std::move(map), qucomm_pipeline(opt.level), opt);
}
Pipeline qucomm_pipeline(Level level, const CommunicationOptions& opt) {
    Pipeline p(level, {Pass::Normalize, Pass::Collectives, Pass::CollectiveFusion}, "qucomm");
    if (opt.recover_controls)
        p.enable(Pass::ControlRecovery).enable(Pass::BooleanRecovery);
    if (level >= Level::L2 && opt.routing) {
        p.enable(Pass::CollectiveRouting).enable(Pass::DiagonalOrder);
        if (opt.adaptive) {
            for (auto pass : {Pass::Commutation, Pass::Visits, Pass::DiagonalFanout})
                p.enable(pass);
            if (opt.compare_reactive)
                p.enable(Pass::ReactiveVisits);
            if (opt.phase_fanout != PhaseFanout::Off)
                p.enable(Pass::PhaseRecovery).enable(Pass::PhaseFanout);
            if (opt.cat_tree != CatTree::Off)
                p.enable(Pass::CatTree);
            if (opt.opportunistic) {
                p.enable(Pass::OpportunisticVisits);
                if (opt.cat_tree != CatTree::Off)
                    p.enable(Pass::OpportunisticCats);
                if (opt.policy.reuse_transfers)
                    p.enable(Pass::TransferReuse);
            }
        }
    }
    if (level >= Level::L3 && opt.buffer) {
        for (auto pass : {Pass::FusionBuffers, Pass::ParityBuffers, Pass::RelayBuffers})
            p.enable(pass);
        if (opt.adaptive && opt.routing) {
            p.enable(Pass::PackedBuffers);
            if (opt.control_placement)
                p.enable(Pass::ControlLayout);
            if (opt.opportunistic)
                p.enable(Pass::CommunicationLayout);
        }
    }
    const bool fixed = opt.cat_tree == CatTree::Required || opt.phase_fanout == PhaseFanout::Cut ||
                       opt.phase_fanout == PhaseFanout::Relay;
    if (opt.autocomm_fallback && !fixed) {
        // A lower-level composition must never import higher-level scheduling.
        p.compare(autocomm_pipeline(level, BurstOptions{.adaptive = true}));
    }
    return p;
}
} // namespace dqc
