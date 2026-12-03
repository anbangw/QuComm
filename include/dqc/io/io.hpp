#pragma once
#include "dqc/compiler/compiler.hpp"
#include <iosfwd>
namespace dqc {
Circuit read_qasm(std::istream&);
void write_trace(std::ostream&, const Result&);
} // namespace dqc
