#pragma once
#include "dqc/runtime/machine.hpp"
#include <optional>

namespace dqc::detail {
// Prefix stars run after their H, suffix stars before it. A suffix wire
// parked at a prefix hub can consume a phase when a prefix star visits it.
struct PhaseCut {
    struct Row {
        Id wire, fence;
        std::vector<Id> before, after, phases;
    };
    std::vector<Row> rows;
    std::vector<std::pair<Id, Id>> visitors;
    Id boundary;
};
std::optional<PhaseCut> plan_phase_cut(const Circuit&, const Machine&, bool keep_members = false);
} // namespace dqc::detail
