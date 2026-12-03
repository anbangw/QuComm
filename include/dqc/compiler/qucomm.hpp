#pragma once
#include "dqc/compiler/autocomm.hpp"
#include "dqc/routing/communication.hpp"

namespace dqc {
using QuOptions = CommunicationOptions;
// Current QuComm recipe, including the same-level latest AutoComm alternative.
Pipeline qucomm_pipeline(Level = Level::L3);
Result compile_qucomm(const Circuit&, Device, Mapping, const CompileOptions& = {});
Pipeline qucomm_pipeline(Level, const CommunicationOptions&);
} // namespace dqc
