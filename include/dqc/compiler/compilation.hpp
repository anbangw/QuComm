#pragma once
#include "dqc/compiler/passes.hpp"
#include "dqc/compiler/pipeline.hpp"

namespace dqc {
// Shared settings for the latest compiler entry points. Pass selection lives in
// Pipeline, not in algorithm-specific flags. level is also the upper bound for
// an explicitly supplied pipeline, including its complete-program alternatives.
struct CompileOptions {
    Level level = Level::L3;
    Objective objective = Objective::Epr;
    Passes passes;
    Timing timing;
    ApproximationOptions approximation;
    Id iterations = 1;
    Id window = 128, commutation_window = 64;
    Id refinements = 2;
    Id lookahead = 16;
    double return_weight = 1;
    bool search_dense_communication = false;
    bool oee = false, label_nodes = false, trace = false, restore = false;
};
struct Result {
    Metrics metrics;
    Pipeline pipeline;
    std::string_view router = "burst";
    std::string_view buffer_plan = "initial";
    Id remapped_qubits = 0;
    Id visit_lookahead = none;
    Id iterations = 1;
    bool commuted = false;
    double approximation_budget = 0, approximation_error_bound = 0;
    std::uint64_t removed_rotations = 0, removed_controlled_rotations = 0;
    std::uint64_t effective_input_gates = 0, effective_input_cx = 0;
    std::uint64_t input_gates = 0, input_cx = 0, remote_cx = 0, remote_gates = 0, placed_remote_cx = 0;
    Mapping placement, final_nodes;
    std::vector<Id> buffers, initial_slots, final_slots, slot_nodes;
    std::vector<Event> events;
    bool trace_available = false;
    Timing trace_timing;
    std::vector<Id> slot_kinds; // 0=data, 1=reserved buffer, 2=communication interface.
    std::vector<Device::Edge> physical_links;
    ExecutionState execution;
};
// Execute an explicit composition with exactly its declared capabilities.
Result compile_pipeline(const Circuit&, Device, Mapping, const Pipeline&, const CompileOptions& = {});
} // namespace dqc
