#include "dqc/compiler/autocomm.hpp"

namespace dqc {
Pipeline autocomm_pipeline(Level level) {
    return autocomm_pipeline(level, BurstOptions{.adaptive = true});
}
Result compile_autocomm(const Circuit& circuit, Device device, Mapping map, const CompileOptions& opt) {
    return compile_pipeline(circuit, std::move(device), std::move(map), autocomm_pipeline(opt.level), opt);
}
Pipeline autocomm_pipeline(Level level, const BurstOptions& opt) {
    Pipeline p(level, {Pass::Normalize, Pass::Bursts, Pass::BurstAggregation}, "autocomm");
    if (level >= Level::L2 && !opt.cat_only)
        p.enable(Pass::BurstProtocol);
    if (level >= Level::L3 && opt.schedule)
        p.enable(Pass::BurstFusion);
    if (level >= Level::L2 && opt.adaptive)
        p.enable(Pass::NetworkBursts).enable(Pass::Commutation);
    return p;
}
} // namespace dqc
