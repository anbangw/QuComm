#pragma once
#include "dqc/runtime/machine.hpp"
#include <optional>

namespace dqc::detail {
struct PhaseMeeting {
    struct Window {
        Id hub;
        std::vector<Id> visitors;
    };
    std::vector<Window> windows;
    std::vector<Id> open_at, close_at;
    std::vector<bool> moved;
    std::vector<std::vector<Id>> after;
};
std::optional<PhaseMeeting> plan_phase_meetings(const Circuit&, const Machine&);
} // namespace dqc::detail
