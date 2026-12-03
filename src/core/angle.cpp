#include "dqc/core/angle.hpp"

#if DQC_ANGLE_BITS == 64
#include <charconv>
#include <cmath>
#include <limits>
#include <numbers>
#else
#include <quadmath.h>
#endif

namespace dqc {
#if DQC_ANGLE_BITS == 64

Angle angle_pi() {
    return std::numbers::pi;
}
Angle angle_ldexp(Angle value, int exponent) {
    return std::ldexp(value, exponent);
}
Angle angle_abs(Angle value) {
    return std::abs(value);
}
bool angle_isfinite(Angle value) {
    return std::isfinite(value);
}
Angle angle_next_up(Angle value) {
    return std::nextafter(value, std::numeric_limits<Angle>::infinity());
}
Angle angle_wrap(Angle value) {
    return angle_abs(value) <= 2 * angle_pi() ? value : std::atan2(std::sin(value), std::cos(value));
}
Angle parse_angle(std::string_view text) {
    Angle value;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}
std::string format_angle(Angle value) {
    char buffer[128];
    const auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                            std::chars_format::general, angle_decimal_digits);
    return std::string(buffer, end);
}
#else

Angle angle_pi() {
    static const Angle value = acosq(-1);
    return value;
}
Angle angle_ldexp(Angle value, int exponent) {
    return ldexpq(value, exponent);
}
Angle angle_abs(Angle value) {
    return fabsq(value);
}
bool angle_isfinite(Angle value) {
    return finiteq(value);
}
Angle angle_next_up(Angle value) {
    return nextafterq(value, __builtin_huge_valq());
}
Angle angle_wrap(Angle value) {
    return angle_abs(value) <= 2 * angle_pi() ? value : atan2q(sinq(value), cosq(value));
}
Angle parse_angle(std::string_view text) {
    const std::string input(text);
    char* end = nullptr;
    const Angle value = strtoflt128(input.c_str(), &end);
    return value;
}
std::string format_angle(Angle value) {
    char buffer[128];
    const int size = quadmath_snprintf(buffer, sizeof(buffer), "%.36Qg", value);
    return std::string(buffer, static_cast<size_t>(size));
}
#endif
} // namespace dqc
