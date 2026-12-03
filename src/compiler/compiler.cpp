#include "compiler/backend.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace dqc {
Result detail::commuting_candidate(const Circuit& raw, const Circuit& ir, const Device& device,
                                   const Options& opt, Result best) {
    if (!detail::enabled(opt, Pass::Commutation) || !opt.commutation_window ||
        detail::only_diagonal_interactions(ir))
        return best;

    // Recover whole predicates before exchanging gates. Reordering their
    // elementary decomposition first would hide exact Toffoli patterns.
    std::optional<Circuit> recovered;
    if (detail::enabled(opt, Pass::ControlRecovery)) {
        recovered = opt.passes.recover_controls(raw);
        if (recovered && detail::enabled(opt, Pass::Normalize))
            recovered = opt.passes.normalization(*recovered);
    }
    Device placed = device;
    placed.buffers = best.buffers;
    auto ordered =
        opt.passes.commutation(recovered ? *recovered : ir, placed, best.placement, opt.commutation_window);
    if (!ordered)
        return best;

    Options trial = opt;
    trial.pipeline->disable(Pass::Commutation)
        .disable(Pass::Normalize)
        .disable(Pass::PhaseRecovery)
        .disable(Pass::ControlRecovery)
        .disable(Pass::BooleanRecovery)
        .clear_alternatives();
    detail::disable_layout_search(trial);
    trial.oee = trial.label_nodes = trial.fold = trial.trace = false;
    trial.restore = opt.restore || opt.iterations > 1;
    trial.iterations = 1; // The caller scales both candidates after comparison.
    Result candidate;
    try {
        candidate = compile(*ordered, placed, best.placement, trial);
    } catch (const NoFeasibleSchedule&) {
        // A legal gate permutation need not be routable by a constrained or
        // custom backend. Retain the already feasible original schedule.
        return best;
    }
    if (!detail::prefer_schedule(candidate.metrics, best.metrics, detail::latency_first(opt)))
        return best;
    if (opt.trace) {
        trial.trace = true;
        candidate = compile(*ordered, placed, best.placement, trial);
    }
    candidate.buffer_plan = best.buffer_plan;
    candidate.commuted = true;
    // Public counters describe the original input, not the recovered candidate.
    candidate.remapped_qubits = 0;
    candidate.placed_remote_cx = 0;
    return candidate;
}
Result detail::finish_schedule(const Circuit& c, Machine& m, const Mapping& map, const Options& opt) {
    if (opt.restore || opt.iterations > 1)
        m.restore();
    for (auto [q, bit] : c.readout)
        m.readout(m.primary[q], bit);
    Result r;
    r.metrics = m.metrics;
    r.metrics.gates = c.gates.size();
    r.buffers = m.device.buffers;
    r.placement = map;
    for (Id s : m.primary)
        r.final_nodes.push_back(m.node[s]);
    r.initial_slots = m.home;
    r.final_slots = m.primary;
    r.slot_nodes = m.node;
    r.trace_available = opt.trace;
    r.trace_timing = m.timing;
    if (opt.trace) {
        r.slot_kinds.resize(m.node.size());
        for (const auto& slots : m.buffers)
            for (Id slot : slots)
                r.slot_kinds[slot] = 1;
        for (const auto& slots : m.ports)
            for (Id slot : slots)
                r.slot_kinds[slot] = 2;
        if (m.device.links.empty()) {
            // Older Device callers provide only the all-pairs routing tables.
            for (Id a = 0; a < m.device.size(); ++a)
                for (Id b = a + 1; b < m.device.size(); ++b)
                    if (auto weight = m.device.link_weight(a, b); weight > 0)
                        r.physical_links.push_back(
                            {a, b, weight, m.device.epr_duration(a, b, m.timing.epr)});
        } else {
            for (Id n = 0; n < m.device.size(); ++n)
                for (auto edge : m.device.links[n])
                    if (n < edge.node)
                        r.physical_links.push_back(
                            {n, edge.node, edge.weight, m.device.epr_duration(n, edge.node, m.timing.epr)});
        }
    }
    r.execution = std::move(m.execution);
    r.events = std::move(m.events);
    return r;
}
static Result compile_exact(const Circuit& raw, Device d, Mapping map, const Options& opt) {
    if (opt.oee)
        map = opt.passes.partition(raw, d, std::move(map));
    if (opt.label_nodes)
        map = label_partitions(raw, d, std::move(map));
    std::uint64_t cx = 0, rem = 0;
    for (const auto& g : raw.gates)
        if (remote(raw, g, map)) {
            ++rem;
            cx += g.op == Op::CX;
        }
    const Circuit* input = &raw;
    Circuit prepared;
    if (detail::enabled(opt, Pass::Normalize)) {
        prepared = opt.passes.normalization(raw);
        input = &prepared;
    }
    if (detail::enabled(opt, Pass::PhaseRecovery))
        if (auto recovered = opt.passes.phase_recovery(*input)) {
            prepared = std::move(*recovered);
            input = &prepared;
        }
    Result r = detail::compile_routes(raw, *input, d, map, opt);
    if (detail::enabled(opt, Pass::ControlRecovery) || detail::enabled(opt, Pass::BooleanRecovery)) {
        auto controls = detail::enabled(opt, Pass::ControlRecovery) ? opt.passes.recover_controls(raw)
                                                                    : std::optional<Circuit>{};
        auto compact = detail::enabled(opt, Pass::BooleanRecovery)
                           ? opt.passes.boolean_recovery(controls ? *controls : raw)
                           : controls;
        if (!compact && controls)
            compact = std::move(controls);
        if (compact) {
            Options trial = opt;
            trial.pipeline->disable(Pass::BooleanRecovery).disable(Pass::ControlRecovery);
            // Stateful user search hooks keep their once-per-input contract.
            if (opt.passes.control_partition != breadth_first_exchange)
                trial.pipeline->disable(Pass::ControlLayout);
            if (opt.passes.commutation != order_commuting_gates)
                trial.pipeline->disable(Pass::Commutation);
            trial.oee = trial.label_nodes = trial.trace = false;
            trial.restore = opt.restore || opt.iterations > 1;
            trial.iterations = 1;
            try {
                auto candidate = compile_exact(*compact, d, map, trial);
                bool prefer = detail::latency_first(opt)
                                  ? detail::prefer_schedule(candidate.metrics, r.metrics, true)
                                  : candidate.metrics.epr() < r.metrics.epr();
                if (prefer) {
                    if (opt.trace) {
                        trial.trace = true;
                        candidate = compile_exact(*compact, d, map, trial);
                    }
                    r = std::move(candidate);
                }
            } catch (const detail::NoFeasibleSchedule&) {
                // Symbolic simplification need not fit a constrained backend.
            }
        }
    }
    r.remapped_qubits = 0;
    r.placed_remote_cx = 0;
    for (Id q = 0; q < raw.qubits; ++q)
        r.remapped_qubits += map[q] != r.placement[q];
    r.input_cx = std::count_if(raw.gates.begin(), raw.gates.end(), [](auto& g) { return g.op == Op::CX; });
    r.input_gates = raw.gates.size();
    r.remote_gates = rem;
    r.remote_cx = cx;
    for (const auto& g : raw.gates)
        if (g.op == Op::CX && remote(raw, g, r.placement))
            ++r.placed_remote_cx;
    r.iterations = opt.iterations;
    if (opt.iterations > 1) {
        auto scale = [&](std::uint64_t& x) {
            x *= opt.iterations;
        };
        scale(r.input_gates);
        scale(r.input_cx);
        scale(r.remote_gates);
        scale(r.remote_cx);
        scale(r.placed_remote_cx);
        scale(r.metrics.cat);
        scale(r.metrics.tp);
        scale(r.metrics.blocks);
        scale(r.metrics.swaps);
        scale(r.metrics.latency);
        scale(r.metrics.gates);
    }
    r.effective_input_gates = r.input_gates;
    r.effective_input_cx = r.input_cx;
    const bool fixed_data = opt.qucomm.cat_tree == CatTree::Required ||
                            opt.qucomm.phase_fanout == PhaseFanout::Cut ||
                            opt.qucomm.phase_fanout == PhaseFanout::Relay;
    if (!fixed_data)
        for (const auto& alternative : opt.pipeline->alternatives()) {
            // Every alternative owns a complete composition at the same level.
            Options trial = opt;
            trial.pipeline = alternative;
            trial.oee = trial.label_nodes = trial.trace = false;
            auto candidate = compile(raw, d, map, trial);
            if (!detail::prefer_schedule(candidate.metrics, r.metrics, detail::latency_first(opt)))
                continue;
            if (opt.trace) {
                trial.trace = true;
                candidate = compile(raw, d, map, trial);
            }
            // Preserve the existing output names for the standard burst recipe.
            if (alternative.name() == "autocomm")
                candidate.router = candidate.router == "burst-relay" ? "autocomm-relay" : "autocomm";
            r = std::move(candidate);
        }

    return r;
}

static Result compile_program(const Circuit& raw, Device device, Mapping map, const Options& opt) {
    if (!opt.approximation.enabled)
        return compile_exact(raw, std::move(device), std::move(map), opt);
    const double budget = opt.approximation.error_budget;

    Circuit prepared = detail::enabled(opt, Pass::Normalize) ? opt.passes.normalization(raw) : raw;
    if (detail::enabled(opt, Pass::PhaseRecovery))
        if (auto recovered = opt.passes.phase_recovery(prepared))
            prepared = std::move(*recovered);
    // Allocate the whole-program budget conservatively across repeated kernels.
    // The budget is independent of the floating-point format used for angles.
    double per_iteration = budget / opt.iterations;
    if (opt.iterations > 1 && per_iteration > 0)
        per_iteration = std::nextafter(per_iteration, 0.);
    auto approximated = opt.passes.approximation(prepared, per_iteration);
    Options exact = opt;
    exact.approximation.enabled = false;
    auto baseline = compile_exact(raw, device, map, exact);
    baseline.approximation_budget = budget;
    if (!approximated.removed_rotations)
        return baseline;
    if (exact.oee)
        map = exact.passes.partition(approximated.circuit, device, std::move(map));
    if (exact.label_nodes)
        map = label_partitions(approximated.circuit, device, std::move(map));
    exact.oee = exact.label_nodes = false;
    Result result;
    try {
        result = compile_exact(approximated.circuit, device, map, exact);
    } catch (const detail::NoFeasibleSchedule&) {
        return baseline;
    }
    const bool latency = detail::latency_first(opt);
    // Zero truncation error is also within the requested budget. Fewer gates can
    // change a routing heuristic, so retain the complete original schedule.
    if (!detail::prefer_schedule(result.metrics, baseline.metrics, latency))
        return baseline;
    // Every routing candidate, including AutoComm fallback, sees the same
    // approximated input. Preserve source counts separately from effective ones.
    auto scaled = [&](std::uint64_t value) {
        return value * opt.iterations;
    };
    result.input_gates = scaled(raw.gates.size());
    result.input_cx = result.remote_gates = result.remote_cx = result.placed_remote_cx = 0;
    for (const auto& g : raw.gates) {
        bool nonlocal = remote(raw, g, map);
        result.remote_gates += nonlocal;
        if (g.op == Op::CX) {
            ++result.input_cx;
            result.remote_cx += nonlocal;
            result.placed_remote_cx += remote(raw, g, result.placement);
        }
    }
    result.input_cx = scaled(result.input_cx);
    result.remote_gates = scaled(result.remote_gates);
    result.remote_cx = scaled(result.remote_cx);
    result.placed_remote_cx = scaled(result.placed_remote_cx);
    result.removed_rotations = scaled(approximated.removed_rotations);
    result.removed_controlled_rotations = scaled(approximated.removed_controlled_rotations);
    result.approximation_budget = budget;
    if (opt.iterations == 1)
        result.approximation_error_bound = approximated.error_bound;
    else if (approximated.error_bound > 0) {
        long double total =
            std::nextafter(static_cast<long double>(approximated.error_bound) * opt.iterations,
                           std::numeric_limits<long double>::infinity());
        double reported = static_cast<double>(total);
        if (reported < total)
            reported = std::nextafter(reported, std::numeric_limits<double>::infinity());
        result.approximation_error_bound = reported;
    }
    // On platforms where long double is binary64, outward rounding of the
    // repeated bound can cross the budget by one ULP. Retain the zero-error plan.
    if (result.approximation_error_bound > budget)
        return baseline;
    return result;
}
Result compile(const Circuit& raw, Device device, Mapping map, const Options& options) {
    Options opt = options;
    opt.objective = detail::compiler_objective(options);
    opt.pipeline = compiler_pipeline(options);
    auto result = compile_program(raw, std::move(device), std::move(map), opt);
    result.pipeline = *opt.pipeline;
    return result;
}
Result compile_pipeline(const Circuit& raw, Device device, Mapping map, const Pipeline& pipeline,
                        const CompileOptions& options) {
    Options opt;
    opt.pipeline = pipeline;
    opt.objective = options.objective;
    opt.passes = options.passes;
    opt.timing = options.timing;
    opt.approximation = options.approximation;
    opt.iterations = options.iterations;
    opt.autocomm.window = opt.qucomm.window = options.window;
    opt.autocomm.refinements = options.refinements;
    opt.commutation_window = options.commutation_window;
    opt.qucomm.policy.lookahead = options.lookahead;
    opt.qucomm.policy.return_weight = options.return_weight;
    opt.qucomm.opportunistic_dense = options.search_dense_communication;
    opt.oee = options.oee;
    opt.label_nodes = options.label_nodes;
    opt.trace = options.trace;
    opt.restore = options.restore;
    return compile(raw, std::move(device), std::move(map), opt);
}
} // namespace dqc
