#pragma once
#include "dqc/core/ir.hpp"
#include <string>

namespace dqc {
// Anchors refer to physical instructions, so state changes survive rescheduling.
struct TracePoint {
    Id event = none;
    bool after = true;
};
struct SlotChange {
    Id slot;
    bool live;
    TracePoint at;
};
struct QubitMove {
    Id qubit, from, to;
    Id first_event;
    std::vector<Id> completed;
};
struct Communication {
    std::string kind;
    Id first_event, last_event; // Inclusive emission range, not temporal order.
    std::vector<Id> path, sources, targets, logical;
};
struct ExecutionState {
    std::vector<SlotChange> slots;
    std::vector<QubitMove> moves;
    std::vector<Communication> communications;
};
} // namespace dqc
