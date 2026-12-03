#pragma once
#include "dqc/compiler/compilation.hpp"

namespace dqc {
using AutoOptions = BurstOptions; // Source compatibility; components are algorithm independent.
// Current AutoComm recipe, including graph-routed bursts and legal gate reordering.
Pipeline autocomm_pipeline(Level = Level::L3);
Result compile_autocomm(const Circuit&, Device, Mapping, const CompileOptions& = {});
// Explicit historical recipe switches, for reproducible ablation experiments.
Pipeline autocomm_pipeline(Level, const BurstOptions&);
} // namespace dqc
