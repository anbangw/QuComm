#include "dqc/runtime/machine.hpp"
#include <algorithm>
#include <iterator>
#include <queue>
#include <tuple>

namespace dqc {
Id Machine::new_slot(Id n, Slot s) {
    Id id = Id(node.size());
    node.push_back(n);
    status.push_back(s);
    return id;
}
Machine::Machine(const Device& d, const Mapping& m, Timing t, bool trace)
    : device(d), timing(t), data(d.size()), ports(d.size()), buffers(d.size()), tracing(trace) {
    for (Id n = 0; n < d.size(); ++n) {
        for (Id k = 0; k < d.data[n] - d.buffers[n]; ++k)
            data[n].push_back(new_slot(n, Slot::Empty));
        for (Id k = 0; k < d.buffers[n]; ++k)
            buffers[n].push_back(new_slot(n, Slot::Empty));
        for (Id k = 0; k < d.ports[n]; ++k)
            ports[n].push_back(new_slot(n, Slot::Empty));
    }
    std::vector<Id> count(d.size());
    for (Id n : m) {
        Id s = data[n][count[n]++];
        home.push_back(s);
        status[s] = Slot::Live;
    }
    primary = home;
    home_slot.resize(node.size());
    for (Id s : home)
        home_slot[s] = true;
    ready.resize(node.size());
    last_measure.resize(node.size(), none);
    if (tracing) {
        last_event.resize(node.size(), none);
        trace_owner.resize(node.size(), none);
        pending_claim.resize(node.size());
        for (Id q = 0; q < home.size(); ++q)
            trace_owner[home[q]] = q;
    }
}
void Machine::set_status(Id slot, Slot state, bool completed) {
    if (status[slot] == state)
        return;
    status[slot] = state;
    if (!tracing)
        return;
    if (state == Slot::Live && !completed)
        pending_claim[slot] = true;
    else if (pending_claim[slot])
        pending_claim[slot] = false; // An unused reservation never occupied a physical cycle.
    else
        execution.slots.push_back({slot, state == Slot::Live, {last_event[slot], true}});
}
void Machine::trace_move(Id from, Id to, Id first) {
    if (!tracing || from == to || trace_owner[from] == none)
        return;
    execution.moves.push_back({trace_owner[from], from, to, first, {last_event[from], last_event[to]}});
    trace_owner[to] = trace_owner[from];
    trace_owner[from] = none;
}
void Machine::trace_swap(Id a, Id b, Id first) {
    if (!tracing)
        return;
    for (auto [from, to] : {std::pair{a, b}, std::pair{b, a}})
        if (trace_owner[from] != none)
            execution.moves.push_back({trace_owner[from], from, to, first, {last_event[a], last_event[b]}});
    std::swap(trace_owner[a], trace_owner[b]);
}
void Machine::trace_communication(std::string_view kind, size_t first, std::span<const Id> route,
                                  std::span<const Id> sources, std::span<const Id> targets,
                                  std::span<const Id> logical) {
    if (!tracing || first == events.size())
        return;
    Communication c{std::string(kind),
                    Id(event_base + first),
                    Id(event_base + events.size() - 1),
                    {route.begin(), route.end()},
                    {sources.begin(), sources.end()},
                    {targets.begin(), targets.end()},
                    {logical.begin(), logical.end()}};
    std::erase(c.logical, none);
    execution.communications.push_back(std::move(c));
}
void Machine::trace_localize(Id, Id from, Id to) {
    if (!tracing || from == to)
        return;
    trace_move(from, to, last_event[from]);
}
Id Machine::spare_port(Id n) const {
    Id best = none;
    for (Id s : ports[n])
        if (status[s] == Slot::Empty && (best == none || ready[s] < ready[best]))
            best = s;
    return best;
}
Id Machine::storage(Id n) const {
    for (Id s : buffers[n])
        if (status[s] == Slot::Empty)
            return s;
    return none;
}
Id Machine::free_count(Id n) const {
    Id k = 0;
    for (auto* set : {&ports[n], &buffers[n]})
        for (Id s : *set)
            k += status[s] == Slot::Empty;
    return k;
}
Id Machine::clean_data(Id n) const {
    for (Id s : data[n])
        if (status[s] == Slot::Empty)
            return s;
    return none;
}
bool Machine::can_relay(Id n) const {
    return spare_port(n) != none && (free_count(n) >= 2 || (idle_data && clean_data(n) != none));
}
Tick Machine::emit(std::string_view op, std::span<const Id> wires, Tick duration, Angle angle, Tick start,
                   Id condition) {
    for (Id s : wires)
        start = std::max(start, ready[s]);
    Tick end = start + duration;
    for (Id s : wires)
        ready[s] = end;
    metrics.latency = std::max(metrics.latency, end);
    if (tracing) {
        Id id = Id(event_base + events.size());
        if (op == "mz")
            last_measure[wires[0]] = id;
        for (Id s : wires) {
            if (pending_claim[s]) {
                execution.slots.push_back({s, true, {id, false}});
                pending_claim[s] = false;
            }
            last_event[s] = id;
        }
        events.push_back(
            {std::string(op), {wires.begin(), wires.end()}, start, end, condition, current_gate, angle});
    }
    return end;
}
void Machine::correct(std::string_view op, Id target, Id measured, Tick time) {
    emit(op, std::span(&target, 1), timing.one, 0, time + timing.bit, last_measure[measured]);
}
void Machine::local(Op op, std::span<const Id> wires, Angle angle) {
    if (op == Op::MCX && wires.size() == 3 && expand_local_toffoli) {
        // Time the recovered gate on the same elementary clock as its input.
        // A finished control can start its next operation while other wires
        // complete the final phase corrections of this decomposition.
        static const Circuit native = [] {
            Circuit gates(3);
            toffoli(gates, 0, 1, 2);
            return gates;
        }();
        for (const auto& g : native.gates) {
            std::array<Id, 2> physical{wires[g.wire[0]], g.count == 2 ? wires[g.wire[1]] : none};
            emit(name(g.op), std::span(physical).first(g.count), g.count == 2 ? timing.two : timing.one);
        }
        return;
    }
    Tick cost = wires.size() == 1 ? timing.one : timing.two;
    if (op == Op::Barrier)
        cost = 0;
    if (op == Op::CRz || op == Op::CP)
        cost = 2 * timing.two + (op == Op::CP ? 3 : 2) * timing.one;
    if (op == Op::MCX)
        cost = (wires.size() == 3 ? 1 : 4 * (wires.size() - 3)) * (6 * timing.two + 9 * timing.one);
    emit(name(op), wires, cost, angle);
}
void Machine::swap_local(Id a, Id b) {
    pulse("swap", {a, b}, 3 * timing.two);
    Slot previous = status[a];
    set_status(a, status[b], true);
    set_status(b, previous, true);
    trace_swap(a, b, tracing ? Id(event_base + events.size() - 1) : none);
}
std::vector<Id> Machine::path(Id a, Id b, std::span<const Id> preferred) const {
    if (a == b)
        return {a};
    const Id source = a;
    std::vector<Id> p{a};
    while (a != b) {
        a = device.step(a, b);
        p.push_back(a);
    }
    if (!adaptive_links || device.links.empty() ||
        (!epr_paths &&
         (p.size() <= 2 || std::all_of(p.begin() + 1, p.end() - 1, [&](Id n) { return can_relay(n); }))))
        return p;
    // A longer clear path can be cheaper than exchanging dirty states on every
    // blocked relay. A relay with two free slots can perform Bell swapping.
    using Entry = std::tuple<double, std::int64_t, Id>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
    std::vector<double> distance(device.size(), std::numeric_limits<double>::infinity());
    std::vector<Id> parent(device.size(), none);
    std::vector<std::int64_t> preference(device.size()), benefit(device.size());
    if (epr_paths)
        for (Id n : preferred)
            ++preference.at(n);
    distance[source] = 0;
    queue.emplace(0, 0, source);
    while (!queue.empty()) {
        auto [cost, negative_benefit, n] = queue.top();
        queue.pop();
        if (cost > distance[n] || -negative_benefit != benefit[n])
            continue;
        if (n == b) {
            std::vector<Id> route;
            for (Id i = b; i != none; i = parent[i])
                route.push_back(i);
            std::reverse(route.begin(), route.end());
            // The dirty route sends at least two additional pairs in each
            // direction per intermediate node. Keep it for a sufficiently long detour.
            bool can_borrow = std::all_of(p.begin() + 1, p.end() - 1,
                                          [&](Id relay) { return spare_port(relay) != none; });
            return !can_borrow || route.size() - 1 <= 1 + 4 * (p.size() - 2) ? route : p;
        }
        for (auto [j, weight] : device.links[n]) {
            if (epr_paths)
                weight = 1;
            auto score = benefit[n] + preference[j];
            if ((j != b && !can_relay(j)) || cost + weight > distance[j] ||
                (cost + weight == distance[j] && score <= benefit[j]))
                continue;
            distance[j] = cost + weight;
            benefit[j] = score;
            parent[j] = n;
            queue.emplace(distance[j], -score, j);
        }
    }
    return p;
}
void Machine::bell(Id a, Id b, bool cat) {
    set_status(a, Slot::Live);
    set_status(b, Slot::Live);
    pulse("epr", {a, b}, device.epr_duration(node[a], node[b], timing.epr));
    if (tracing)
        events.back().cat_epr = cat;
    if (cat)
        ++metrics.cat;
    else
        ++metrics.tp;
}
bool Machine::can_prepare(Id from, Id to) const {
    if (from == to || spare_port(from) == none || spare_port(to) == none)
        return false;
    auto nodes = path(from, to);
    return std::all_of(nodes.begin() + 1, nodes.end() - 1, [&](Id n) { return can_relay(n); });
}
double Machine::transfer_price(Id from, Id to) const {
    if (from == to || (!epr_paths && device.step(from, to) == to))
        return device.dist(from, to);
    auto p = path(from, to);
    bool dirty = std::any_of(p.begin() + 1, p.end() - 1, [&](Id n) { return !can_relay(n); });
    double cost = 0;
    for (size_t i = 1; i < p.size(); ++i) {
        Id a = p[i - 1], b = p[i];
        unsigned pairs = 1;
        if (dirty && i + 1 < p.size())
            pairs = (free_count(b) >= 2 ? 2 : 3) + (free_count(a) >= 2 ? 2 : 3);
        cost += pairs * (epr_paths ? 1 : device.link_weight(a, b));
    }
    return cost;
}
std::pair<Id, Id> Machine::prepare(std::span<const Id> p, bool cat) {
    Id left = spare_port(p.front()), right = spare_port(p[1]);
    bell(left, right, cat);
    for (size_t i = 1; i + 1 < p.size(); ++i) {
        Id park = storage(p[i]);
        if (park == none && idle_data && spare_port(p[i]) == none)
            park = clean_data(p[i]);
        if (park != none) {
            swap_local(right, park);
            right = park;
        }
        Id a = spare_port(p[i]), b = spare_port(p[i + 1]);
        bell(a, b, cat);
        local(Op::CX, {right, a});
        local(Op::H, {right});
        Tick z = pulse("mz", {right}, timing.measure), x = pulse("mz", {a}, timing.measure);
        correct("if_x", b, a, x);
        correct("if_z", b, right, z);
        set_status(right, Slot::Empty);
        set_status(a, Slot::Empty);
        right = b;
    }
    return {left, right};
}
Id Machine::connected_transfer(Id src, std::span<const Id> p, bool cat, Id landing) {
    size_t first = events.size();
    Id logical = tracing ? trace_owner[src] : none;
    Slot previous = status[src];
    set_status(src, Slot::Live);
    auto finish = [&](Id target) {
        trace_communication(cat ? "cat" : "teleport", first, p, std::span(&src, 1), std::span(&target, 1),
                            std::span(&logical, 1));
        if (!cat)
            trace_move(src, target, Id(event_base + first));
        return target;
    };
    auto [a, b] = prepare(p, cat);
    // Park the destination Bell half while the sender performs its
    // Bell measurement. Pauli corrections now apply directly to the landing.
    if (!cat && landing != none && landing != b) {
        swap_local(b, landing);
        b = landing;
    }
    local(Op::CX, {src, a});
    if (!cat)
        local(Op::H, {src});
    Tick x = pulse("mz", {a}, timing.measure);
    correct("if_x", b, a, x);
    set_status(a, Slot::Empty);
    if (cat)
        set_status(src, previous);
    if (!cat) {
        Tick z = pulse("mz", {src}, timing.measure);
        correct("if_z", b, src, z);
        set_status(src, Slot::Empty);
    }
    if (landing == none)
        landing = storage(p.back());
    if (landing == b)
        return finish(b);
    if (landing != none) {
        swap_local(b, landing);
        return finish(landing);
    }
    return finish(b);
}
Id Machine::transfer(Id src, Id dst, bool cat, Id landing) {
    auto p = path(node[src], dst);
    bool bridge = true;
    for (size_t i = 1; i + 1 < p.size(); ++i)
        if (!can_relay(p[i]))
            bridge = false;
    if (bridge)
        return connected_transfer(src, p, cat, landing);
    // With a single interface a full relay cannot perform entanglement swapping.
    // Borrow a data wire at each relay, then undo the permutation after transfer.
    std::vector<Id> trail{src};
    for (size_t i = 1; i + 1 < p.size(); ++i) {
        Id s = data[p[i]].front();
        adjacent_exchange(trail.back(), s);
        trail.push_back(s);
    }
    Id out = connected_transfer(trail.back(), std::array{p[p.size() - 2], dst}, cat, landing);
    for (size_t i = trail.size() - 1; i > 0; --i)
        adjacent_exchange(trail[i - 1], trail[i]);
    return out;
}
Id Machine::share(Id s, Id n, Id logical_wire) {
    if (logical_wire != none && node[s] != n && device.step(node[s], n) == n)
        return share_neighbor(s, n, logical_wire);
    Id slot = transfer(s, n, true, none);
    if (tracing && logical_wire != none)
        execution.communications.back().logical = {logical_wire};
    return slot;
}
Id Machine::share_neighbor(Id s, Id n, Id logical_wire) {
    Id from = node[s];
    size_t bell = events.size();
    Id slot = connected_transfer(s, std::array{from, n}, true, none);
    if (tracing && logical_wire != none) {
        auto& e = events[bell];
        e.cat_wire = logical_wire;
        e.cat_parent = s;
        e.cat_member = slot;
        execution.communications.back().logical = {logical_wire};
    }
    return slot;
}
void Machine::unshare(Id parent, Id copy) {
    apply_phase(parent, measure_cat(copy));
}
PhaseCorrection Machine::measure_cat(Id copy) {
    local(Op::H, {copy});
    Tick m = pulse("mz", {copy}, timing.measure);
    set_status(copy, Slot::Empty);
    return {last_measure[copy], m + timing.bit};
}
void Machine::apply_phase(Id representative, PhaseCorrection correction) {
    emit("if_z", std::span(&representative, 1), timing.one, 0, correction.ready, correction.measurement);
}
Id Machine::teleport(Id s, Id n, Id landing) {
    return transfer(s, n, false, landing);
}
void Machine::adjacent_exchange(Id s, Id t) {
    size_t first = events.size();
    std::array logical{tracing ? trace_owner[s] : none, tracing ? trace_owner[t] : none};
    ++metrics.swaps;
    Slot was_s = status[s], was_t = status[t];
    set_status(s, Slot::Live);
    set_status(t, Slot::Live);
    if (free_count(node[t]) >= 2) {
        Id tmp = connected_transfer(s, std::array{node[s], node[t]}, false, none);
        connected_transfer(t, std::array{node[t], node[s]}, false, s);
        swap_local(tmp, t);
    } else {
        for (auto [a, b] : {std::pair{s, t}, std::pair{t, s}, std::pair{s, t}}) {
            Id rep = connected_transfer(a, std::array{node[a], node[b]}, true, none);
            local(Op::CX, {rep, b});
            unshare(a, rep);
        }
        trace_swap(s, t, Id(event_base + first));
    }
    set_status(s, was_t, true);
    set_status(t, was_s, true);
    trace_communication("exchange", first, std::array{node[s], node[t]}, std::array{s, t}, std::array{t, s},
                        logical);
}
void Machine::exchange(Id s, Id t) {
    if (node[s] == node[t]) {
        swap_local(s, t);
        return;
    }
    auto p = path(node[s], node[t]);
    std::vector<Id> chain{s};
    for (size_t i = 1; i + 1 < p.size(); ++i)
        chain.push_back(data[p[i]].front());
    chain.push_back(t);
    for (size_t i = 1; i < chain.size(); ++i)
        adjacent_exchange(chain[i - 1], chain[i]);
    for (size_t i = chain.size() - 2; i > 0; --i)
        adjacent_exchange(chain[i - 1], chain[i]);
}
void Machine::move_primary(Id q, Id dst, std::span<const Id> pinned, Id preferred_victim) {
    Id s = primary[q];
    if (node[s] == dst)
        return;
    Id landing = none;
    if (node[home[q]] == dst && status[home[q]] == Slot::Empty)
        landing = home[q];
    if (landing == none)
        for (Id slot : data[dst])
            if (home_slot[slot] && status[slot] == Slot::Empty) {
                landing = slot;
                break;
            }
    if (landing == none && idle_data)
        landing = clean_data(dst);
    if (landing != none || free_count(dst) >= 2) {
        primary[q] = teleport(s, dst, landing);
        return;
    }
    // An occupied data slot is a legitimate victim only if its logical wire
    // is not pinned by the current gate. Preserve the complete permutation.
    if (preferred_victim != none && node[primary.at(preferred_victim)] == dst &&
        std::find(pinned.begin(), pinned.end(), preferred_victim) == pinned.end()) {
        exchange(s, primary[preferred_victim]);
        std::swap(primary[q], primary[preferred_victim]);
        return;
    }
    for (Id r = 0; r < primary.size(); ++r)
        if (node[primary[r]] == dst && std::find(pinned.begin(), pinned.end(), r) == pinned.end()) {
            exchange(s, primary[r]);
            std::swap(primary[q], primary[r]);
            return;
        }
    // An idle data wire permits a physical swap even without a spare buffer.
    Id empty = clean_data(dst);
    exchange(s, empty);
    primary[q] = empty;
}
void Machine::restore() {
    for (Id q = 0; q < primary.size(); ++q)
        if (primary[q] != home[q]) {
            Id s = primary[q], dest = home[q];
            auto it = std::find(primary.begin(), primary.end(), dest);
            if (it != primary.end()) {
                exchange(s, dest);
                *it = s;
            } else if (node[s] == node[dest])
                swap_local(s, dest);
            else
                teleport(s, node[dest], dest);
            primary[q] = dest;
        }
}

// A speculative routing attempt copies resource state. It records only its new
// instructions, keeping measurement references absolute across transaction boundaries.
Machine::Machine(const Machine& p, size_t base)
    : device(p.device), timing(p.timing), metrics(p.metrics), home(p.home), primary(p.primary),
      node(p.node), data(p.data), ports(p.ports), buffers(p.buffers), status(p.status),
      current_gate(p.current_gate), adaptive_links(p.adaptive_links), epr_paths(p.epr_paths),
      idle_data(p.idle_data), expand_local_toffoli(p.expand_local_toffoli), tracing(p.tracing),
      event_base(base), ready(p.ready), home_slot(p.home_slot), last_measure(p.last_measure),
      last_event(p.last_event), trace_owner(p.trace_owner), pending_claim(p.pending_claim) {}
Machine Machine::trial() const {
    return Machine(*this, event_base + events.size());
}
void Machine::commit(Machine&& trial) {
    metrics = trial.metrics;
    events.insert(events.end(), std::make_move_iterator(trial.events.begin()),
                  std::make_move_iterator(trial.events.end()));
    primary = std::move(trial.primary);
    status = std::move(trial.status);
    ready = std::move(trial.ready);
    last_measure = std::move(trial.last_measure);
    last_event = std::move(trial.last_event);
    trace_owner = std::move(trial.trace_owner);
    pending_claim = std::move(trial.pending_claim);
    auto append = [](auto& to, auto& from) {
        to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
    };
    append(execution.slots, trial.execution.slots);
    append(execution.moves, trial.execution.moves);
    append(execution.communications, trial.execution.communications);
    current_gate = trial.current_gate;
}

Id Machine::share_product(std::span<const Id> controls, Id dest) {
    if (controls.size() == 1)
        return share(controls.front(), dest);
    Id src = node[controls.front()];
    return share_product_path(controls, path(src, dest));
}
Id Machine::share_product_neighbor(std::span<const Id> controls, Id dest) {
    if (controls.size() == 1)
        return share_neighbor(controls.front(), dest);
    Id src = node[controls.front()];
    return share_product_path(controls, std::array{src, dest});
}
Id Machine::share_product_path(std::span<const Id> controls, std::span<const Id> route) {
    size_t first = events.size();
    std::vector<Id> logical;
    if (tracing)
        for (Id slot : controls)
            logical.push_back(trace_owner[slot]);
    auto [a, b] = prepare(route, true);
    std::vector<Id> wires(controls.begin(), controls.end());
    wires.push_back(a);
    local(Op::MCX, wires);
    Tick x = pulse("mz", {a}, timing.measure);
    correct("if_x", b, a, x);
    set_status(a, Slot::Empty);
    Id buf = storage(route.back());
    if (buf != none) {
        swap_local(b, buf);
        b = buf;
    }
    trace_communication("predicate", first, route, controls, std::span(&b, 1), logical);
    return b;
}
void Machine::unshare_product(std::span<const Id> controls, Id copy) {
    if (controls.size() == 1) {
        unshare(controls.front(), copy);
        return;
    }
    local(Op::H, {copy});
    Tick t = pulse("mz", {copy}, timing.measure);
    // Measurement in X produces (-1)^(m AND(controls)); remove that phase
    // locally, also when other predicates remain entangled with these controls.
    Tick cost =
        controls.size() == 2 ? timing.two : (4 * controls.size() - 8) * (6 * timing.two + 9 * timing.one);
    emit("if_mcz", controls, cost, 0, t + timing.bit, last_measure[copy]);
    set_status(copy, Slot::Empty);
}
void Machine::readout(Id wire, Id bit) {
    pulse("measure", {wire}, timing.measure);
    if (tracing)
        events.back().classical_bit = bit;
}
} // namespace dqc
