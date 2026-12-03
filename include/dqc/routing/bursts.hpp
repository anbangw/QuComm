#pragma once
#include "dqc/runtime/machine.hpp"

namespace dqc {
struct Access {
    Id qubit;
    unsigned mask;
};
struct Block {
    std::vector<Id> gates;
    std::vector<Access> access;
    Id source = none, peer = none, remote_gates = 0;
};
enum class Scheme { Local, CatZ, CatX, Teleport };
struct BurstOptions {
    Id window = 128; // maximum skipped units in a merge attempt, zero = exhaustive
    Id refinements = 2;
    bool schedule = true, cat_only = false;
    bool adaptive = false; // Compare the paper schedule with graph-routed, reusable Cat bursts.
    bool prefer_latency = false;
};
std::vector<Block> aggregate_bursts(const Circuit&, const Mapping&, BurstOptions = {});
std::vector<Block> split_cat_bursts(const Circuit&, const Mapping&, const std::vector<Block>&);
Scheme assign_burst(const Circuit&, const Mapping&, const Block&);
void schedule_bursts(const Circuit&, const Mapping&, const std::vector<Block>&, Machine&, bool fuse = true,
                     decltype(&assign_burst) assignment = assign_burst);
void schedule_network_bursts(const Circuit&, const Mapping&, const std::vector<Block>&, Machine&,
                             bool fuse = true, decltype(&assign_burst) assignment = assign_burst);
void gate_by_gate(const Circuit&, Machine&, bool use_swaps = false);
void physical_gate(const Circuit&, Id gate, Machine&);
void single_remote_gate(const Circuit&, Id gate, Machine&);
} // namespace dqc
