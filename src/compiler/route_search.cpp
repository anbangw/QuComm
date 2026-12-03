#include "compiler/backend.hpp"
#include <algorithm>
#include <numeric>
#include <tuple>

namespace dqc::detail {
namespace {
bool mesh_enabled(const Options& opt, bool diagonal) {
    return enabled(opt, Pass::Visits) || (diagonal && enabled(opt, Pass::DiagonalFanout));
}
bool extra_candidates(const Options& opt) {
    return enabled(opt, Pass::OpportunisticVisits) || enabled(opt, Pass::OpportunisticCats) ||
           enabled(opt, Pass::CommunicationLayout);
}
bool prefer(const Result& a, const Result& b, const Options& opt) {
    return prefer_schedule(a.metrics, b.metrics, latency_first(opt));
}

std::optional<Circuit> visit_controls(const Circuit& raw, const Options& opt) {
    std::optional<Circuit> recovered;
    if (enabled(opt, Pass::ControlRecovery))
        recovered = opt.passes.recover_controls(raw);
    if (recovered && enabled(opt, Pass::Normalize))
        recovered = opt.passes.normalization(*recovered);
    return recovered;
}

Result search_buffers(const Circuit& raw, const Circuit& ir, const Device& original, const Mapping& origin,
                      const Options& opt, bool diagonal) {
    bool adaptive = mesh_enabled(opt, diagonal);
    bool restore = opt.restore || opt.iterations > 1;
    Options trial = opt;
    trial.trace = false;
    std::optional<Circuit> recovered;
    if (adaptive && !diagonal)
        recovered = visit_controls(raw, opt);
    const Circuit& compact = recovered ? *recovered : ir;
    auto mesh = [&](const Device& d, const Mapping& map, const Options& options,
                    Id horizon = none) -> std::optional<Result> {
        Machine m(d, map, options.timing, options.trace);
        auto policy = options.qucomm.policy;
        if (horizon != none)
            policy.lookahead = horizon;
        bool fanout = diagonal && enabled(options, Pass::DiagonalFanout);
        if (!fanout && !enabled(options, Pass::Visits))
            return std::nullopt;
        // Opportunistic visits are a separately selected, complete candidate.
        policy.opportunistic = false;
        policy.reuse_transfers = enabled(options, Pass::TransferReuse);
        bool routed =
            fanout ? options.passes.fanout(compact, m) : options.passes.visits(compact, m, policy, restore);
        if (!routed)
            return std::nullopt;
        auto result = finish_schedule(compact, m, map, options);
        result.router = fanout ? "fanout" : (policy.relay_cats ? "visits-relay" : "visits");
        if (!fanout)
            result.visit_lookahead = policy.lookahead;
        return result;
    };
    // If this schedule attains the endpoint-fanout bound across all layouts,
    // the legacy router and a buffer search cannot further reduce its EPR count.
    if (adaptive && diagonal && !latency_first(opt) && opt.passes.fanout == route_diagonal_mesh &&
        opt.passes.buffering == design_buffers && opt.passes.pack_buffers == pack_visit_buffers &&
        std::find(original.ports.begin(), original.ports.end(), 1) == original.ports.end()) {
        if (auto bound = dense_fanout_bound(ir, original)) {
            auto result = mesh(original, origin, trial);
            if (result && result->metrics.epr() == *bound)
                return opt.trace ? mesh(original, origin, opt).value() : std::move(*result);
        }
    }
    std::optional<Circuit> ordered;
    if (diagonal && enabled(opt, Pass::DiagonalOrder))
        ordered = opt.passes.diagonal(ir, origin);
    const Circuit& input = ordered ? *ordered : ir;
    auto classic = [&](const Device& d, const Mapping& map, const Options& options) {
        if (ordered && map != origin)
            return compile_base_routes(options.passes.diagonal(ir, map), d, map, options);
        return compile_base_routes(input, d, map, options);
    };
    auto evaluate = [&](const Device& d, const Mapping& map, const Options& options) {
        Result result = classic(d, map, options);
        if (adaptive && result.metrics.epr()) {
            auto alternate = mesh(d, map, options);
            if (alternate && prefer(*alternate, result, opt))
                result = std::move(*alternate);
            if (!diagonal && enabled(options, Pass::ReactiveVisits) && options.qucomm.policy.lookahead) {
                auto reactive = mesh(d, map, options, 0);
                if (reactive && prefer(*reactive, result, opt))
                    result = std::move(*reactive);
            }
        }
        return result;
    };
    if (!buffer_search(opt) && !adaptive)
        return classic(original, origin, opt);
    Device device = original;
    Mapping placement = origin;
    Result best = evaluate(device, placement, trial);
    auto keep = [&](Device layout, Mapping map, Result result, std::string_view plan) {
        if (!prefer(result, best, opt))
            return false;
        result.buffer_plan = plan;
        best = std::move(result);
        device = std::move(layout);
        placement = std::move(map);
        return true;
    };
    auto consider = [&](const Device& layout, const Mapping& map, std::string_view plan) {
        if (layout.buffers != device.buffers || map != placement)
            keep(layout, map, evaluate(layout, map, trial), plan);
    };
    if (buffer_search(opt) && best.metrics.epr()) {
        Device layout = original;
        Mapping map = origin;
        if (enabled(opt, Pass::FusionBuffers)) {
            Device ideal = original;
            std::fill(ideal.ports.begin(), ideal.ports.end(), ir.qubits);
            auto demand = opt.passes.fusion(input, origin, ideal, opt.qucomm.window);
            opt.passes.buffering(input, demand, layout, map);
            consider(layout, map, "fusion");
        }
        layout = original;
        map = origin;
        if (enabled(opt, Pass::ParityBuffers) && opt.passes.parity_buffers(input, layout, map))
            consider(layout, map, "predicate");
        if (enabled(opt, Pass::RelayBuffers))
            for (Id n : opt.passes.relay_order(input, device, placement)) {
                if (device.ports[n] != 1 || device.buffers[n])
                    continue;
                layout = device;
                map = placement;
                if (opt.passes.reserve_buffer(input, layout, map, n,
                                              std::numeric_limits<std::int64_t>::max()))
                    consider(layout, map, "relay");
            }
        const bool limited =
            std::find(original.ports.begin(), original.ports.end(), 1) != original.ports.end();
        if (enabled(opt, Pass::PackedBuffers)) {
            for (Id slots = 0; slots <= (limited ? 2u : 0u); ++slots) {
                layout = original;
                map = origin;
                if (opt.passes.pack_buffers(layout, map, slots, {}))
                    consider(layout, map, "packed");
            }
        }
        // Remove unnecessary resting places from a packed multicast plan.
        // Score a real fanout schedule after reassigning the displaced data.
        if (enabled(opt, Pass::PackedBuffers) && adaptive && diagonal && limited &&
            best.buffer_plan == "packed" && original.size() <= 16) {
            bool improved;
            do {
                improved = false;
                const auto caps = best.buffers;
                for (Id n = 0; n < caps.size(); ++n) {
                    if (caps[n] <= original.buffers[n])
                        continue;
                    auto ceilings = caps;
                    --ceilings[n];
                    layout = original;
                    map = origin;
                    if (!opt.passes.pack_buffers(layout, map, 2, ceilings))
                        continue;
                    auto result = mesh(layout, map, trial);
                    if (result && keep(layout, map, std::move(*result), "pruned"))
                        improved = true;
                }
            } while (improved);
        }
    }
    if (opt.trace) {
        const bool visit =
            best.router == "fanout" || best.router == "visits" || best.router == "visits-relay";
        auto traced = visit ? mesh(device, placement, opt, best.visit_lookahead).value()
                            : classic(device, placement, opt);
        traced.buffer_plan = best.buffer_plan;
        return traced;
    }
    return best;
}

std::string_view phase_router(PhaseFanout order) {
    if (order == PhaseFanout::Meet)
        return "cx-fanout-meet";
    return order == PhaseFanout::Early ? "cx-fanout-early" : "cx-fanout-late";
}
} // namespace

bool phase_fanout_enabled(const Options& opt) {
    return enabled(opt, Pass::PhaseFanout) && opt.qucomm.phase_fanout != PhaseFanout::Off;
}

static Result incumbent(const Circuit& raw, const Circuit& ir, const Device& device, const Mapping& origin,
                        const Options& opt) {
    const bool diagonal = only_diagonal_interactions(ir);
    const auto mode = opt.qucomm.phase_fanout;
    if (!diagonal || !phase_fanout_enabled(opt) ||
        std::none_of(ir.gates.begin(), ir.gates.end(),
                     [](const Gate& g) { return g.op == Op::CP || g.op == Op::CRz; }))
        return search_buffers(raw, ir, device, origin, opt, diagonal);

    // The endpoint-cover bound prunes only the original placement search.
    // Stars meeting away from both homes are scored after that search.
    Options trial = opt;
    trial.trace = false;
    auto schedule = [&](const Result& layout, const Device& placed, PhaseFanout order,
                        bool trace) -> std::optional<Result> {
        Machine machine(placed, layout.placement, opt.timing, trace);
        if (!opt.passes.phase_fanout(ir, machine, order))
            return std::nullopt;
        auto result = finish_schedule(ir, machine, layout.placement, opt);
        result.router = phase_router(order);
        result.buffer_plan = layout.buffer_plan;
        return result;
    };
    auto placed = device;
    auto score = [&](Result baseline) {
        placed.buffers = baseline.buffers;
        for (auto order : {PhaseFanout::Meet, PhaseFanout::Early, PhaseFanout::Late}) {
            if (mode != PhaseFanout::Auto && mode != order)
                continue;
            auto candidate = schedule(baseline, placed, order, false);
            if (!candidate || (mode != order && !prefer(*candidate, baseline, opt)))
                continue;
            bool saved_pairs = candidate->metrics.epr() < baseline.metrics.epr();
            baseline = std::move(*candidate);
            if (order == PhaseFanout::Meet && mode == PhaseFanout::Auto && saved_pairs &&
                !latency_first(opt)) {
                // The remaining two candidates visit operand homes. Once their
                // lower bound is strictly worse, neither can win the EPR objective.
                auto floor = dense_fanout_bound(ir, placed);
                if (floor && baseline.metrics.epr() < *floor)
                    break;
            }
        }
        return baseline;
    };
    auto best = score(search_buffers(raw, ir, device, origin, trial, diagonal));
    Options replay = opt;
    if (latency_first(opt) && buffer_search(opt) && mode == PhaseFanout::Auto) {
        // Reorientation changes the critical path. Retain the EPR placement
        // as a latency candidate when the two placement searches disagree.
        trial.objective = Objective::Epr;
        auto other = search_buffers(raw, ir, device, origin, trial, diagonal);
        if (other.placement != best.placement || other.buffers != best.buffers)
            other = score(std::move(other));
        if (prefer(other, best, opt)) {
            best = std::move(other);
            replay.objective = Objective::Epr;
        }
    }
    if (!opt.trace)
        return best;
    placed.buffers = best.buffers;
    for (auto order : {PhaseFanout::Early, PhaseFanout::Late, PhaseFanout::Meet})
        if (best.router == phase_router(order))
            return schedule(best, placed, order, true).value();
    return search_buffers(raw, ir, device, origin, replay, diagonal);
}

static Result route_legacy_unordered(const Circuit& raw, const Circuit& ir, const Device& device,
                                     const Mapping& origin, const Options& opt) {
    auto mode = opt.qucomm.cat_tree;
    auto phase = opt.qucomm.phase_fanout;
    bool cut = phase == PhaseFanout::Cut || phase == PhaseFanout::Relay;
    bool required = mode == CatTree::Required || cut;
    bool diagonal = only_diagonal_interactions(ir);
    if (!enabled(opt, Pass::CatTree))
        return incumbent(raw, ir, device, origin, opt);
    bool stars = diagonal && phase_fanout_enabled(opt);
    // On a uniform fabric with two free interfaces per node, elementary
    // phase stars already broadcast one Cat per tree edge.
    bool weighted = std::any_of(device.links.begin(), device.links.end(), [](const auto& links) {
        return std::any_of(links.begin(), links.end(), [](auto edge) { return edge.weight != 1; });
    });
    bool same_stars = !required && stars && !weighted && device.link_timings.empty() &&
                      opt.passes.cat_tree == route_cat_tree &&
                      std::find(device.ports.begin(), device.ports.end(), 1) == device.ports.end() &&
                      std::any_of(ir.gates.begin(), ir.gates.end(),
                                  [](const Gate& g) { return g.op == Op::CRz || g.op == Op::CP; });
    if (same_stars && phase != PhaseFanout::Auto)
        return incumbent(raw, ir, device, origin, opt);

    std::optional<Result> best;
    Options trial = opt;
    trial.trace = false;
    Device placed = device;
    Mapping map = origin;
    auto visit_policy = opt.qucomm.policy;
    visit_policy.opportunistic = false;
    visit_policy.reuse_transfers = enabled(opt, Pass::TransferReuse);
    std::string_view plan = "initial";
    if (!required || buffer_search(opt)) {
        auto previous = incumbent(raw, ir, device, origin, trial);
        placed.buffers = previous.buffers;
        map = previous.placement;
        if (previous.visit_lookahead != none)
            visit_policy.lookahead = previous.visit_lookahead;
        plan = previous.buffer_plan;
        if (!required)
            best = std::move(previous);
    }
    PhaseFanout winner = PhaseFanout::Auto;
    std::optional<Circuit> lowered;
    auto schedule = [&](PhaseFanout order, bool trace) -> std::optional<Result> {
        Machine machine(placed, map, opt.timing, trace);
        if (!opt.passes.cat_tree(ir, machine, order)) {
            if (!required || order != PhaseFanout::Off || opt.passes.cat_tree != route_cat_tree ||
                std::none_of(ir.gates.begin(), ir.gates.end(),
                             [](const Gate& g) { return g.op == Op::MCX; }))
                return {};
            // A wide predicate need not fit simultaneously. For a required
            // fixed-data route the elementary decomposition can use dirty bridges.
            if (!lowered)
                lowered = lower_controls(ir);
            if (!opt.passes.cat_tree(*lowered, machine, order))
                return {};
        }
        auto r = finish_schedule(ir, machine, map, opt);
        r.buffer_plan = plan;
        switch (order) {
        case PhaseFanout::Early:
            r.router = "cat-tree-early";
            break;
        case PhaseFanout::Late:
            r.router = "cat-tree-late";
            break;
        case PhaseFanout::Meet:
            r.router = "cat-tree-meet";
            break;
        case PhaseFanout::Cut:
            r.router = "cat-tree-cut";
            break;
        case PhaseFanout::Relay:
            r.router = "cat-tree-relay";
            break;
        default:
            r.router = "cat-tree";
        }
        return r;
    };
    if (!best || best->metrics.epr()) {
        // A full one-port fabric cannot grow any incoming Cat further.
        bool single_port_full =
            std::all_of(placed.ports.begin(), placed.ports.end(), [](Id p) { return p == 1; }) &&
            std::accumulate(placed.data.begin(), placed.data.end(), std::uint64_t{}) == map.size();
        for (auto order : {PhaseFanout::Cut, PhaseFanout::Relay, PhaseFanout::Early, PhaseFanout::Late,
                           PhaseFanout::Meet, PhaseFanout::Off}) {
            if (order == PhaseFanout::Relay && phase == PhaseFanout::Auto && single_port_full &&
                opt.passes.cat_tree == route_cat_tree)
                continue;
            if (same_stars && order != PhaseFanout::Cut && order != PhaseFanout::Relay)
                continue;
            if (stars ? (order == PhaseFanout::Off || (phase != PhaseFanout::Auto && order != phase))
                      : order != PhaseFanout::Off)
                continue;
            if (auto r = schedule(order, false); r && (!best || prefer(*r, *best, opt))) {
                best = std::move(r);
                winner = order;
            }
        }
    }
    if (!best)
        throw NoFeasibleSchedule(
            "no fixed-data Cat schedule for the selected gates, phase order and capacity");
    if (!required && enabled(opt, Pass::Visits) && !diagonal && placed.size() > 2 && best->metrics.epr() &&
        opt.passes.visits == route_mesh_visits && !visit_policy.relay_cats) {
        auto recovered = visit_controls(raw, opt);
        const Circuit& input = recovered ? *recovered : ir;
        visit_policy.relay_cats = true;
        auto visits = [&](bool trace) -> std::optional<Result> {
            Machine m(placed, map, opt.timing, trace);
            if (!opt.passes.visits(input, m, visit_policy, opt.restore || opt.iterations > 1))
                return {};
            auto r = finish_schedule(input, m, map, opt);
            r.router = "visits-relay";
            r.visit_lookahead = visit_policy.lookahead;
            r.buffer_plan = plan;
            return r;
        };
        if (auto r = visits(false); r && prefer(*r, *best, opt))
            return opt.trace ? visits(true).value() : std::move(*r);
    }
    if (!opt.trace)
        return std::move(*best);
    if (winner != PhaseFanout::Auto)
        return schedule(winner, true).value();
    return incumbent(raw, ir, device, origin, opt);
}

static Result route_unordered(const Circuit& raw, const Circuit& ir, const Device& device,
                              const Mapping& origin, const Options& opt) {
    auto best = route_legacy_unordered(raw, ir, device, origin, opt);
    if ((!enabled(opt, Pass::OpportunisticVisits) && !enabled(opt, Pass::OpportunisticCats)) ||
        latency_first(opt) || !best.metrics.epr())
        return best;
    const auto phase = opt.qucomm.phase_fanout;
    const bool fixed = opt.qucomm.cat_tree == CatTree::Required || phase == PhaseFanout::Cut ||
                       phase == PhaseFanout::Relay;
    const bool try_cats =
        enabled(opt, Pass::OpportunisticCats) &&
        (phase == PhaseFanout::Auto || phase == PhaseFanout::Off || phase == PhaseFanout::Relay);
    auto recovered = visit_controls(raw, opt);
    const auto& input = recovered ? *recovered : ir;
    Device selected = device;
    selected.buffers = best.buffers;
    Mapping selected_map = best.placement;
    const auto selected_plan = best.buffer_plan;
    Device winning_device = selected;
    Mapping winning_map = selected_map;
    MeshPolicy winning_policy;
    bool won = false, winning_cat = false;
    auto schedule = [&](const Device& d, const Mapping& map, bool cat, MeshPolicy policy,
                        bool trace) -> std::optional<Result> {
        Machine m(d, map, opt.timing, trace);
        m.adaptive_links = m.epr_paths = true;
        bool ok = cat ? opt.passes.opportunistic_cats(ir, m, PhaseFanout::Off)
                      : opt.passes.visits(input, m, policy, opt.restore || opt.iterations > 1);
        if (!ok)
            return {};
        auto r = finish_schedule(cat ? ir : input, m, map, opt);
        r.router = cat ? "cat-tree-opportunistic" : "visits-opportunistic";
        if (!cat)
            r.visit_lookahead = policy.lookahead;
        return r;
    };
    auto consider = [&](const Device& d, const Mapping& map, std::string_view plan, bool cat,
                        MeshPolicy policy) {
        auto candidate = schedule(d, map, cat, policy, false);
        // These extra candidates optimize communication count only. Keep the
        // incumbent on an EPR tie, regardless of execution time.
        if (!candidate || candidate->metrics.epr() >= best.metrics.epr())
            return;
        candidate->buffer_plan = plan;
        best = std::move(*candidate);
        winning_device = d;
        winning_map = map;
        winning_policy = policy;
        winning_cat = cat;
        won = true;
    };
    auto evaluate = [&](const Device& d, const Mapping& map, std::string_view plan) {
        if (try_cats)
            consider(d, map, plan, true, {});
        if (!fixed && enabled(opt, Pass::OpportunisticVisits)) {
            auto policy = opt.qucomm.policy;
            policy.relay_cats = policy.opportunistic = true;
            // Changing a residence decision can change later opportunities.
            // Retain the original visit policy as a full schedule candidate.
            for (bool reuse : {false, true}) {
                if (reuse && !enabled(opt, Pass::TransferReuse))
                    break;
                policy.reuse_transfers = reuse;
                policy.lookahead = opt.qucomm.policy.lookahead;
                consider(d, map, plan, false, policy);
                if (policy.lookahead && enabled(opt, Pass::ReactiveVisits)) {
                    policy.lookahead = 0;
                    consider(d, map, plan, false, policy);
                }
            }
        }
    };
    evaluate(selected, selected_map, selected_plan);
    if (selected.buffers != device.buffers || selected_map != origin)
        evaluate(device, origin, "initial");
    if (won && opt.trace) {
        auto traced = schedule(winning_device, winning_map, winning_cat, winning_policy, true).value();
        traced.buffer_plan = best.buffer_plan;
        return traced;
    }
    return best;
}

static Result route_placement(const Circuit& raw, const Circuit& ir, const Device& device,
                              const Mapping& origin, const Options& opt) {
    // Compare gate orders for each placement before the L3 placement comparison.
    // This keeps both optimizations monotone under the selected schedule objective.
    return commuting_candidate(raw, ir, device, opt, route_unordered(raw, ir, device, origin, opt));
}

static Result compile_placed(const Circuit& raw, const Circuit& ir, const Device& device,
                             const Mapping& origin, const Options& opt) {
    if (!enabled(opt, Pass::ControlLayout) || only_diagonal_interactions(ir))
        return route_placement(raw, ir, device, origin, opt);
    bool controls =
        std::any_of(ir.gates.begin(), ir.gates.end(), [](const Gate& g) { return g.op == Op::MCX; });
    if (!controls)
        controls = visit_controls(raw, opt).has_value();
    if (!controls)
        return route_placement(raw, ir, device, origin, opt);

    // Preserve complete schedules from both placements, including Cat trees,
    // buffer plans and predicate reuse. The exact compute/uncompute gates survive.
    Options trial = opt;
    trial.trace = false;
    auto map = opt.passes.control_partition(raw, device, contiguous(raw.qubits, device));
    map = label_partitions(raw, device, std::move(map));
    if (map == origin)
        return route_placement(raw, ir, device, origin, opt);
    auto best = route_placement(raw, ir, device, origin, trial);
    auto candidate = route_placement(raw, ir, device, map, trial);
    bool improved = prefer(candidate, best, opt);
    if (improved)
        best = std::move(candidate);
    if (opt.trace)
        best = route_placement(raw, ir, device, improved ? map : origin, opt);
    if (improved)
        best.buffer_plan = "controls";
    return best;
}

Result compile_routes(const Circuit& raw, const Circuit& ir, const Device& device, const Mapping& origin,
                      const Options& opt) {
    if (!extra_candidates(opt) || latency_first(opt))
        return compile_placed(raw, ir, device, origin, opt);
    Options previous = opt;
    previous.trace = false;
    previous.pipeline->disable(Pass::OpportunisticVisits)
        .disable(Pass::OpportunisticCats)
        .disable(Pass::CommunicationLayout);
    // Complete phase graphs on an uncongested uniform fabric already have
    // specialized star, cut and relay planners. Bound generic search work;
    // this is a search policy, not an endpoint-bound optimality claim.
    if (!opt.qucomm.opportunistic_dense && ir.qubits >= 64 && phase_fanout_enabled(opt) &&
        only_diagonal_interactions(ir) && opt.passes.opportunistic_cats == route_opportunistic_cat_tree &&
        opt.passes.communication_layout == communication_layouts &&
        std::all_of(device.ports.begin(), device.ports.end(), [](Id p) { return p >= 2; }) &&
        std::all_of(device.links.begin(), device.links.end(),
                    [](const auto& row) {
                        return std::all_of(row.begin(), row.end(),
                                           [](auto edge) { return edge.weight == 1; });
                    }) &&
        dense_fanout_bound(ir, device)) {
        previous.trace = opt.trace;
        return compile_placed(raw, ir, device, origin, previous);
    }
    auto baseline = compile_placed(raw, ir, device, origin, previous);
    if (!baseline.metrics.epr()) {
        if (opt.trace) {
            previous.trace = true;
            baseline = compile_placed(raw, ir, device, origin, previous);
        }
        return baseline;
    }
    auto best = compile_placed(raw, ir, device, origin, opt);
    // Layout candidates account for communication epochs and relay storage;
    // the complete emitted schedule, including restoration, decides acceptance.
    auto layouts = enabled(opt, Pass::CommunicationLayout) && best.metrics.epr()
                       ? opt.passes.communication_layout(ir, device, origin)
                       : std::vector<CommunicationLayout>{};
    Options trial = opt;
    trial.trace = false;
    disable_layout_search(trial);
    for (const auto& candidate : layouts) {
        Device placed = device;
        placed.buffers = candidate.buffers;
        if (candidate.placement == best.placement && candidate.buffers == best.buffers)
            continue;
        std::optional<Result> result;
        try {
            result = route_placement(raw, ir, placed, candidate.placement, trial);
        } catch (const NoFeasibleSchedule&) {
            continue;
        }
        if (result->metrics.epr() >= best.metrics.epr())
            continue;
        if (opt.trace) {
            auto traced = trial;
            traced.trace = true;
            result = route_placement(raw, ir, placed, candidate.placement, traced);
        }
        result->buffer_plan = "communication";
        best = std::move(*result);
    }
    // A changed intermediate winner can alter later heuristic searches. Keep
    // the entire previous pipeline as a candidate, not just its local routes.
    if (best.metrics.epr() >= baseline.metrics.epr()) {
        if (opt.trace) {
            previous.trace = true;
            baseline = compile_placed(raw, ir, device, origin, previous);
        }
        return baseline;
    }
    return best;
}
} // namespace dqc::detail
