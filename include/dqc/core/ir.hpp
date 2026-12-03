#pragma once

#include "dqc/core/angle.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

namespace dqc {
using Id = std::uint32_t;
inline constexpr Id none = std::numeric_limits<Id>::max();
enum class Op : std::uint8_t { H, X, Y, Z, S, Sdg, T, Tdg, Rx, Ry, Rz, CX, CZ, CRz, CP, MCX, Barrier };
enum class Axis : unsigned char { X = 1, Z = 2, Other = 4 };
struct Gate {
    Op op;
    std::array<Id, 2> wire;
    Id count, offset, cx_count;
    Angle angle;
};
struct Circuit {
    explicit Circuit(Id width = 0) : qubits(width) {}
    Id qubits;
    std::vector<Gate> gates;
    std::vector<Id> operands;
    Id classical_bits = 0;
    std::vector<std::pair<Id, Id>> readout;
    std::span<const Id> args(const Gate& gate) const;
    void add(Op op, std::span<const Id> wires, Angle angle = 0);
    void add(Op op, std::initializer_list<Id> wires, Angle angle = 0) {
        add(op, std::span(wires.begin(), wires.size()), angle);
    }
};
std::string_view name(Op op);
Axis axis(Op op, Id operand, Id arity);
bool commutes(const Circuit&, const Gate&, const Gate&);
Circuit fold_phases(const Circuit&);
Circuit propagate_paulis(const Circuit&);
Circuit normalize(const Circuit&);
void toffoli(Circuit&, Id a, Id b, Id target);
void dirty_mcx(Circuit&, std::span<const Id> controls, Id target, std::span<const Id> borrowed);
// Exact lowering with borrowed wires when available, controlled phases otherwise.
void lower_mcx(Circuit&, std::span<const Id> controls, Id target);
Circuit lower_controls(const Circuit&);
} // namespace dqc
