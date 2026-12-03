#pragma once

#include <string>
#include <string_view>

#ifndef DQC_ANGLE_BITS
#define DQC_ANGLE_BITS 128
#endif

namespace dqc {
// Use the selected IEEE format throughout the angle IR and physical instructions.
// Timing and heuristic costs have independent types. The default is binary128.
#if DQC_ANGLE_BITS == 64
using Angle = double;
inline constexpr std::string_view angle_format = "binary64";
inline constexpr int angle_significand_bits = 53;
inline constexpr int angle_decimal_digits = 17;
#elif DQC_ANGLE_BITS == 128
using Angle = __float128;
inline constexpr std::string_view angle_format = "binary128";
inline constexpr int angle_significand_bits = 113;
inline constexpr int angle_decimal_digits = 36;
#endif
inline constexpr int angle_storage_bits = DQC_ANGLE_BITS;

Angle angle_pi();
Angle angle_ldexp(Angle, int exponent);
Angle angle_abs(Angle);
bool angle_isfinite(Angle);
Angle angle_next_up(Angle);
// Modulo 2*pi for unconditional rotations, equivalent up to global phase.
Angle angle_wrap(Angle);
Angle parse_angle(std::string_view);
// Enough decimal digits to round-trip every finite value of the selected format.
std::string format_angle(Angle);
} // namespace dqc
