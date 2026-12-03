#pragma once
#include "dqc/optimization/approximation.hpp"
#include "dqc/routing/communication.hpp"
#include "dqc/optimization/communication_layout.hpp"
#include "dqc/optimization/commutation.hpp"

namespace dqc {
// Stage hooks are per compilation. Independent workers can use different
// optimizers without a shared registry or allocation in a gate-level loop.
struct Passes {
    decltype(&normalize) normalization = normalize;
    decltype(&extreme_exchange) partition = extreme_exchange;
    decltype(&aggregate_bursts) aggregation = aggregate_bursts;
    decltype(&assign_burst) assignment = assign_burst;
    decltype(&schedule_bursts) scheduling = schedule_bursts;
    decltype(&schedule_network_bursts) network_scheduling = schedule_network_bursts;
    decltype(&fuse_collectives) fusion = fuse_collectives;
    decltype(&order_diagonal_fanouts) diagonal = order_diagonal_fanouts;
    decltype(&route_collectives) routing = route_collectives;
    decltype(&design_buffers) buffering = design_buffers;
    decltype(&design_parity_buffers) parity_buffers = design_parity_buffers;
    decltype(&relay_priority) relay_order = relay_priority;
    decltype(&reserve_buffer_slot) reserve_buffer = reserve_buffer_slot;
    decltype(&recover_toffolis) recover_controls = recover_toffolis;
    // Optional full-program candidate after elementary control recovery.
    decltype(&recover_boolean_networks) boolean_recovery = recover_boolean_networks;
    decltype(&route_mesh_visits) visits = route_mesh_visits;
    decltype(&route_diagonal_mesh) fanout = route_diagonal_mesh;
    decltype(&pack_visit_buffers) pack_buffers = pack_visit_buffers;
    decltype(&route_phase_fanout) phase_fanout = route_phase_fanout;
    decltype(&recover_cx_fanouts) phase_recovery = recover_cx_fanouts;
    decltype(&route_cat_tree) cat_tree = route_cat_tree;
    decltype(&route_opportunistic_cat_tree) opportunistic_cats = route_opportunistic_cat_tree;
    decltype(&communication_layouts) communication_layout = communication_layouts;
    decltype(&breadth_first_exchange) control_partition = breadth_first_exchange;
    decltype(&order_commuting_gates) commutation = order_commuting_gates;
    decltype(&prune_small_rotations) approximation = prune_small_rotations;
};
} // namespace dqc
