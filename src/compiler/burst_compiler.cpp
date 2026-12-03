#include "compiler/backend.hpp"
#include <algorithm>

namespace dqc::detail {
namespace {
std::vector<Block> elementary_bursts(const Circuit& c, const Mapping& map) {
    std::vector<Block> blocks;
    for (Id i = 0; i < c.gates.size(); ++i) {
        const auto& g = c.gates[i];
        Block b;
        b.gates.push_back(i);
        b.remote_gates = remote(c, g, map);
        if (b.remote_gates) {
            b.source = g.wire[0];
            b.peer = map[g.wire[1]];
        }
        Id index = 0;
        for (auto q : c.args(g))
            b.access.push_back({q, unsigned(axis(g.op, index++, g.count))});
        blocks.push_back(std::move(b));
    }
    return blocks;
}
} // namespace

Result compile_bursts(const Circuit& ir, const Device& d, const Mapping& map, const Options& opt) {
    const bool grouped = enabled(opt, Pass::GroupedControls);
    Circuit lowered;
    const Circuit* input = &ir;
    if (!grouped &&
        std::any_of(ir.gates.begin(), ir.gates.end(), [](const Gate& g) { return g.op == Op::MCX; })) {
        lowered = lower_controls(ir);
        if (enabled(opt, Pass::Normalize))
            lowered = opt.passes.normalization(lowered);
        input = &lowered;
    }
    auto aggregate = [&](const Circuit& c) {
        auto blocks = enabled(opt, Pass::BurstAggregation) ? opt.passes.aggregation(c, map, opt.autocomm)
                                                           : elementary_bursts(c, map);
        if (!enabled(opt, Pass::BurstProtocol))
            blocks = split_cat_bursts(c, map, blocks);
        return blocks;
    };
    auto blocks = grouped ? std::vector<Block>{} : aggregate(*input);
    auto schedule = [&](bool network, bool trace) {
        Machine machine(d, map, opt.timing, trace);
        machine.adaptive_links = network;
        auto bursts = network ? opt.passes.network_scheduling : opt.passes.scheduling;
        auto emit = [&](const Circuit& c, const std::vector<Block>& groups) {
            bursts(c, map, groups, machine, enabled(opt, Pass::BurstFusion), opt.passes.assignment);
        };
        if (grouped) {
            // Native multi-controls can appear anywhere in an ordinary sequence.
            // Flush adjacent elementary gates at each control gate, keeping barriers;
            // use exact lowering only when that individual predicate cannot fit.
            Circuit pending(ir.qubits);
            auto flush = [&] {
                if (!pending.gates.empty()) {
                    emit(pending, aggregate(pending));
                    pending = Circuit(ir.qubits);
                }
            };
            for (Id i = 0; i < ir.gates.size(); ++i) {
                const auto& gate = ir.gates[i];
                if (gate.op != Op::MCX) {
                    pending.add(gate.op, ir.args(gate), gate.angle);
                    pending.gates.back().cx_count = gate.cx_count;
                    continue;
                }
                flush();
                if (route_independent_parities(ir, std::span(&i, 1), machine)) {
                    ++machine.metrics.blocks;
                    continue;
                }
                Circuit kernel(ir.qubits);
                auto wires = ir.args(gate);
                lower_mcx(kernel, wires.first(wires.size() - 1), wires.back());
                emit(kernel, aggregate(kernel));
            }
            flush();
        } else
            emit(*input, blocks);
        auto result = finish_schedule(ir, machine, map, opt);
        result.metrics.gates = input->gates.size();
        if (network)
            result.router = "burst-relay";
        return result;
    };
    const bool compare = enabled(opt, Pass::NetworkBursts);
    auto best = schedule(false, opt.trace && !compare);
    if (compare) {
        auto other = schedule(true, false);
        const bool network = prefer_schedule(other.metrics, best.metrics, latency_first(opt));
        if (opt.trace)
            best = schedule(network, true);
        else if (network)
            best = std::move(other);
    }
    return best;
}

Result compile_base_routes(const Circuit& ir, const Device& d, const Mapping& map, const Options& opt) {
    std::optional<Result> best;
    auto keep = [&](Result result) {
        if (!best || prefer_schedule(result.metrics, best->metrics, latency_first(opt)))
            best = std::move(result);
    };
    if (enabled(opt, Pass::Collectives)) {
        std::vector<Collective> groups;
        if (enabled(opt, Pass::CollectiveFusion))
            groups = opt.passes.fusion(ir, map, d, opt.qucomm.window);
        else
            for (Id i = 0; i < ir.gates.size(); ++i) {
                auto wires = ir.args(ir.gates[i]);
                groups.push_back({{i}, {wires.begin(), wires.end()}, remote(ir, ir.gates[i], map)});
            }
        Machine machine(d, map, opt.timing, opt.trace);
        opt.passes.routing(ir, groups, machine, enabled(opt, Pass::CollectiveRouting));
        auto result = finish_schedule(ir, machine, map, opt);
        result.router = "collective";
        keep(std::move(result));
    }
    if (enabled(opt, Pass::Bursts))
        keep(compile_bursts(ir, d, map, opt));
    if (!best || enabled(opt, Pass::GateCat) || enabled(opt, Pass::GateTeleport)) {
        auto input = lower_controls(ir);
        for (bool teleport : {false, true}) {
            if (best && !enabled(opt, teleport ? Pass::GateTeleport : Pass::GateCat))
                continue;
            if (!best && !teleport && enabled(opt, Pass::GateTeleport) && !enabled(opt, Pass::GateCat))
                continue;
            Machine machine(d, map, opt.timing, opt.trace);
            gate_by_gate(input, machine, teleport);
            auto result = finish_schedule(ir, machine, map, opt);
            result.metrics.gates = input.gates.size();
            result.router = teleport ? "gate-teleport" : "gate-cat";
            keep(std::move(result));
        }
    }
    return std::move(*best);
}
} // namespace dqc::detail
