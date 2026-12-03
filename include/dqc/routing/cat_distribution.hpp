#pragma once
#include "dqc/runtime/machine.hpp"

namespace dqc {
// Preserve leaves other wires' live Cat members in place. Reclaim may measure
// an unpinned member in X to free a slot and defer its phase correction.
enum class CatSpace { Preserve, Reclaim };

// One instance per physical schedule. A family represents one logical Z
// observable (or an X observable rotated into Z by the caller). Close the
// family before a noncommuting write, an incompatible basis change or readout.
class CatDistribution {
  public:
    explicit CatDistribution(Machine&);
    CatDistribution(const CatDistribution&) = delete;
    CatDistribution& operator=(const CatDistribution&) = delete;

    Id at(Id wire, Id node) const; // Primary or current Cat slot at this node, or none.
    std::span<const Id> members(Id wire) const {
        return copies.at(wire);
    } // Ancilla slots only.
    // Among equally short feasible paths, prefer visiting these future sites.
    // This never adds Bell links to the current transfer. Repeated sites weight
    // their potential reuse; an empty span restores the ordinary path policy.
    void prefer_nodes(std::span<const Id>);
    // Minimum additional physical Bell links from a sendable member, or none.
    Id distance(Id wire, Id destination, CatSpace = CatSpace::Preserve);
    Id distance_to_any(Id wire, std::span<const Id> destinations, CatSpace, Id pinned_wire = none);
    // Reuse a resident member or create one. Return its physical slot, or none.
    Id extend(Id wire, Id destination, CatSpace = CatSpace::Preserve);
    // Return the physical representative at the nearest feasible destination.
    // A pinned family's slots remain valid, e.g. the other operand of a phase.
    Id extend_to_any(Id wire, std::span<const Id> destinations, CatSpace, Id pinned_wire = none);
    // Greedily attach the nearest outstanding terminal to the growing family.
    // Failure leaves the physical machine and all live families unchanged.
    bool cover(Id wire, std::span<const Id> destinations, CatSpace = CatSpace::Preserve);

    void touch(Id slot);
    void adopt_copy(Id wire, Id slot); // Register a Cat already prepared by another protocol.
    bool retire(Id wire, Id node);
    // Decode the family onto an existing member, consuming all other members
    // (including the old primary) and their pending phase corrections. No EPR.
    // The caller must invalidate predicates and decode an X-basis family.
    bool localize(Id wire, Id node);
    void close(Id wire);
    void close_all();

  private:
    struct Room {
        bool can_receive, can_forward, can_send;
    };
    Machine& m;
    std::vector<std::vector<Id>> copies;
    std::vector<std::vector<Device::Link>> fallback_links;
    std::vector<std::vector<PhaseCorrection>> pending;
    std::vector<Id> owner, last_use, parent, queue, senders, chain;
    std::vector<Id> preference, depth;
    std::vector<std::uint64_t> benefit;
    bool hinted = false;
    std::vector<unsigned char> wanted, present;
    std::vector<Room> room;
    std::vector<std::pair<Id, Id>> edges;

    Room space_at(Id node, Id wire, CatSpace, Id pinned) const;
    Id plan(Id wire, std::span<const Id>, CatSpace, Id pinned, bool all);
    void emit(Id wire, CatSpace, Id pinned);
    bool reclaimable(Id slot, Id wire, CatSpace, Id pinned) const;
    void free_port(Id node, Id wire, CatSpace, Id pinned);
    void drop(Id slot);
};
} // namespace dqc
