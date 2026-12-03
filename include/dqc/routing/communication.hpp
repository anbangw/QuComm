#pragma once
#include "dqc/routing/bursts.hpp"
#include <optional>

namespace dqc {
struct MeshPolicy {
    Id lookahead = 16;           // Future uses of each candidate logical wire.
    double return_weight = 1;    // Price of the next required relocation, in link weights.
    bool relay_cats = false;     // Retain intermediate Cat members between visits.
    bool opportunistic = false;  // Consume legal interactions at intermediate and resident sites.
    bool reuse_transfers = true; // Also localize Cats, borrow idle data and select useful TP waypoints.
};
enum class PhaseFanout { Off, Early, Late, Meet, Auto, Cut, Relay };
enum class CatTree { Off, Auto, Required };
struct CommunicationOptions {
    Id window = 128;
    bool routing = true, buffer = true;
    bool adaptive = true, recover_controls = true, prefer_latency = false;
    bool compare_reactive = true;
    bool autocomm_fallback = true;    // Bound unconstrained results by adaptive AutoComm.
    bool control_placement = true;    // Compare complete L3 schedules for alternative control layouts.
    bool opportunistic = true;        // Additional EPR-saving path, residence and L3 layout candidates.
    bool opportunistic_dense = false; // Also search large complete phase graphs with generic routers.
    MeshPolicy policy;
    PhaseFanout phase_fanout = PhaseFanout::Auto;
    CatTree cat_tree = CatTree::Auto;
};
struct Collective {
    std::vector<Id> gates, wires;
    bool nonlocal = false;
};
Id fusion_cost(std::span<const Id> wires, const Mapping&, const Device&);
std::vector<Collective> fuse_collectives(const Circuit&, const Mapping&, const Device&, Id window = 128);
bool reserve_buffer_slot(const Circuit&, Device&, Mapping&, Id node,
                         std::int64_t max_increase = std::numeric_limits<std::int64_t>::max());
std::vector<Id> relay_priority(const Circuit&, const Device&, const Mapping&);
bool design_parity_buffers(const Circuit&, Device&, Mapping&);
void design_buffers(const Circuit&, const std::vector<Collective>& ideal, Device&, Mapping&);
bool pack_visit_buffers(Device&, Mapping&, Id relay_slots, std::span<const Id> ceilings = {});
void route_collectives(const Circuit&, const std::vector<Collective>&, Machine&, bool optimize = true);
// Compute node-local partial ANDs, share them up the routing tree and uncompute.
bool route_independent_parities(const Circuit&, std::span<const Id> gate_ids, Machine&);
bool route_parities(const Circuit&, std::span<const Id> gate_ids, Machine&);
Circuit order_diagonal_fanouts(const Circuit&, const Mapping&);
std::optional<Circuit> recover_toffolis(const Circuit&);
// Exact GF(2) recovery of X/CX/MCX networks, including dirty borrowed wires.
// Controls have arbitrary arity; bounded symbolic work may leave a region intact.
std::optional<Circuit> recover_boolean_networks(const Circuit&);
std::optional<Circuit> recover_cx_fanouts(const Circuit&);
bool route_mesh_visits(const Circuit&, Machine&, const MeshPolicy&, bool restore);
bool route_diagonal_mesh(const Circuit&, Machine&);
// Early/Late anchor phase stars at a fence. Meet lets overlapping stars use a shared relay.
bool route_phase_fanout(const Circuit&, Machine&, PhaseFanout);
// Off consumes gates in circuit order. Relay grows from all available Cat
// members, retaining phase-bank members across a dense cut when applicable.
// Early, Late, Meet and Cut batch commuting phase stars at their legal fences.
bool route_cat_tree(const Circuit&, Machine&, PhaseFanout order = PhaseFanout::Off);
bool route_opportunistic_cat_tree(const Circuit&, Machine&, PhaseFanout order = PhaseFanout::Off);
std::optional<std::uint64_t> dense_fanout_bound(const Circuit&, const Device&);
bool route_phase_tree(const Circuit&, Id gate, Machine&);
} // namespace dqc
