#pragma once
#include "dqc/runtime/execution.hpp"
#include "dqc/hardware/hardware.hpp"
#include <string>

namespace dqc {
using Tick = std::uint64_t; // one tenth of a CX time
struct Timing {
    Tick one = 1, two = 10, measure = 50, epr = 120, bit = 10;
};
struct Metrics {
    std::uint64_t cat = 0, tp = 0, swaps = 0, gates = 0, blocks = 0;
    Tick latency = 0;
    double peak_remote_cx_per_epr = 0;
    std::uint64_t epr() const {
        return cat + tp;
    }
};
struct Event {
    std::string op;
    std::vector<Id> wires;
    Tick start, end;
    Id condition, gate;
    Angle angle;
    Id classical_bit = none;
    Id cat_wire = none, cat_parent = none, cat_member = none;
    bool cat_epr = false;
};
struct PhaseCorrection {
    Id measurement;
    Tick ready;
};
enum class Slot { Empty, Live };
class Machine {
  public:
    Machine(const Device&, const Mapping&, Timing = {}, bool trace = false);
    const Device& device;
    Timing timing;
    Metrics metrics;
    std::vector<Event> events;
    ExecutionState execution;
    std::vector<Id> home, primary, node;
    std::vector<std::vector<Id>> data, ports, buffers;
    std::vector<Slot> status;
    Id current_gate = none;
    bool adaptive_links = false;
    bool epr_paths = false; // Rank clean transfer paths by physical Bell pairs, not link weights.
    bool idle_data = false; // EPR candidates may use vacant data slots for transit and residence.
    bool expand_local_toffoli = false;
    Id spare_port(Id n) const;
    Id storage(Id n) const;
    Id free_count(Id n) const;
    Id clean_data(Id n) const;
    bool can_relay(Id n) const; // One free interface and a second clean working slot.
    bool can_prepare(Id from, Id to) const;
    double transfer_price(Id from, Id to) const;
    // EPR paths break equal-hop ties by useful waypoints, never by adding links.
    std::vector<Id> transfer_path(Id from, Id to, std::span<const Id> preferred = {}) const {
        return path(from, to, preferred);
    }
    void local(Op, std::span<const Id> wires, Angle angle = 0);
    void local(Op op, std::initializer_list<Id> wires, Angle angle = 0) {
        local(op, std::span(wires.begin(), wires.size()), angle);
    }
    void swap_local(Id a, Id b);
    // Resource lifetimes are independent of gate activity. Reservations start
    // at their first physical use; releases occur after the last physical use.
    void set_status(Id slot, Slot state, bool completed = false);
    void trace_localize(Id logical, Id from, Id to);
    Id share(Id source, Id destination, Id logical_wire = none);
    // Extend a GHZ state over one physical link, even in a weighted mesh.
    Id share_neighbor(Id source, Id destination, Id logical_wire = none);
    void unshare(Id parent, Id copy);
    PhaseCorrection measure_cat(Id copy);
    void apply_phase(Id representative, PhaseCorrection);
    Tick ready_at(Id slot) const {
        return ready[slot];
    }
    Id share_product(std::span<const Id> controls, Id destination);
    Id share_product_neighbor(std::span<const Id> controls, Id destination);
    void unshare_product(std::span<const Id> controls, Id copy);
    void readout(Id wire, Id bit);
    Id teleport(Id source, Id destination, Id landing = none);
    void exchange(Id s, Id t);
    void move_primary(Id q, Id destination, std::span<const Id> pinned = {}, Id preferred_victim = none);
    void restore();
    Machine trial() const;
    void commit(Machine&& trial);

  private:
    Machine(const Machine& parent, size_t event_base);
    bool tracing;
    size_t event_base = 0;
    std::vector<Tick> ready;
    std::vector<bool> home_slot;
    std::vector<Id> last_measure;
    std::vector<Id> last_event, trace_owner;
    std::vector<bool> pending_claim;
    void trace_move(Id from, Id to, Id first);
    void trace_swap(Id a, Id b, Id first);
    void trace_communication(std::string_view, size_t first, std::span<const Id> path,
                             std::span<const Id> sources, std::span<const Id> targets,
                             std::span<const Id> logical);
    std::vector<Id> path(Id, Id, std::span<const Id> preferred = {}) const;
    Tick emit(std::string_view, std::span<const Id>, Tick, Angle = 0, Tick = 0, Id = none);
    Tick pulse(std::string_view op, std::initializer_list<Id> args, Tick time) {
        return emit(op, std::span(args.begin(), args.size()), time);
    }
    void correct(std::string_view, Id, Id, Tick);
    void bell(Id, Id, bool);
    std::pair<Id, Id> prepare(std::span<const Id>, bool);
    Id transfer(Id, Id, bool, Id);
    Id connected_transfer(Id, std::span<const Id>, bool, Id);
    Id share_product_path(std::span<const Id> controls, std::span<const Id> path);
    void adjacent_exchange(Id, Id);
    Id new_slot(Id, Slot);
};
} // namespace dqc
