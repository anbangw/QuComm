#pragma once
#include "dqc/hardware/hardware.hpp"

namespace dqc {
struct CommunicationLayout {
    Mapping placement;
    std::vector<Id> buffers;
};
// At most four capacity-valid candidates, scored with physical-link hop counts
// and interactions deduplicated within compatible Pauli-basis epochs. This is
// a bounded greedy/best-prefix heuristic; compare complete routed schedules.
// Storage is reserved from existing data capacity, never added to the device.
std::vector<CommunicationLayout> communication_layouts(const Circuit&, const Device&, const Mapping&);
} // namespace dqc
