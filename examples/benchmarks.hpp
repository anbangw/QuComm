#pragma once
#include "dqc/core/ir.hpp"
namespace dqc {
// The generator retains the complete source; C++ callers select approximation
// through CompileOptions::approximation when compiling it.
Circuit benchmark(std::string_view family, Id qubits, std::uint64_t seed = 1);
} // namespace dqc
