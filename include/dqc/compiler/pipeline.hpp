#pragma once
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace dqc {
enum class Level { L1 = 1, L2, L3 };
enum class Objective { Epr, Latency };
// L1: logical structure and grouping. L2: protocol and path selection.
// L3: transfer scheduling, physical buffers and alternative initial layouts.
enum class Pass {
    Normalize,
    ControlRecovery,
    BooleanRecovery,
    PhaseRecovery,
    Commutation,
    Bursts,
    BurstAggregation,
    BurstProtocol,
    BurstFusion,
    NetworkBursts,
    Collectives,
    CollectiveFusion,
    CollectiveRouting,
    DiagonalOrder,
    Visits,
    DiagonalFanout,
    PhaseFanout,
    CatTree,
    OpportunisticVisits,
    OpportunisticCats,
    TransferReuse,
    ReactiveVisits,
    FusionBuffers,
    ParityBuffers,
    RelayBuffers,
    PackedBuffers,
    ControlLayout,
    CommunicationLayout,
    GateCat,
    GateTeleport,
    GroupedControls
};
struct PassInfo {
    Pass id;
    std::string_view name;
    Level stage;
    std::string_view description;
    std::optional<Pass> prerequisite = std::nullopt;
};
std::span<const PassInfo> pass_catalog();
const PassInfo& pass_info(Pass);
std::optional<Pass> find_pass(std::string_view);

// A composition selects independent capabilities. The executor orders their
// dependencies (IR -> routes -> layouts); insertion order has no hidden meaning.
// Alternatives compare complete programs, including restoration and repetition.
class Pipeline {
  public:
    explicit Pipeline(Level ceiling = Level::L3, std::string name = "custom");
    Pipeline(Level, std::initializer_list<Pass>, std::string name = "custom");
    Pipeline& enable(Pass);
    Pipeline& disable(Pass); // Also remove it from whole-program alternatives.
    Pipeline& compare(Pipeline);
    Pipeline& clear_alternatives();
    bool contains(Pass) const;
    Level level() const {
        return ceiling_;
    }
    const std::string& name() const {
        return name_;
    }
    std::span<const Pass> passes() const {
        return passes_;
    }
    std::span<const Pipeline> alternatives() const {
        return alternatives_;
    }

  private:
    Level ceiling_;
    std::string name_;
    std::vector<Pass> passes_;
    std::vector<Pipeline> alternatives_;
};
} // namespace dqc
