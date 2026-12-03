#pragma once
#include "dqc/compiler/autocomm.hpp"
#include "dqc/compiler/qucomm.hpp"

namespace dqc {
// Compatibility API for existing research programs. New callers use
// compile_autocomm / compile_qucomm and the common CompileOptions settings.
enum class Algorithm { AutoComm, QuComm, GpCat, GpTp };
struct Options {
    Passes passes;
    // An explicit composition takes precedence over legacy recipe switches.
    std::optional<Pipeline> pipeline;
    std::optional<Objective> objective;
    std::optional<Level> level;
    Algorithm algorithm = Algorithm::AutoComm;
    AutoOptions autocomm;
    QuOptions qucomm;
    Timing timing;
    ApproximationOptions approximation;
    Id iterations = 1;
    Id commutation_window = 64;
    bool commutation = true;
    bool grouped_controls = false, label_nodes = false, fold = true, oee = false, trace = false,
         restore = false, diagonal_order = true;
};
Pipeline compiler_pipeline(const Options&);
Result compile(const Circuit&, Device, Mapping, const Options& = {});
} // namespace dqc
