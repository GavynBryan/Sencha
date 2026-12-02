#pragma once

#include <bit>
#include <cstdint>

// Deterministic float to IEEE fp16, rounding to nearest even, and its inverse.
// Inline, since extraction packs one per particle.
[[nodiscard]] inline std::uint16_t FloatToHalf(float value)
{
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    const std::uint32_t sign = (bits >> 16) & 0x8000u;
    const std::int32_t exponent =
        static_cast<std::int32_t>((bits >> 23) & 0xFFu) - 127 + 15;
    std::uint32_t mantissa = bits & 0x007FFFFFu;

    if (exponent >= 31)
    {
        // Overflow to infinity; NaN keeps a mantissa bit.
        const std::uint32_t nan = ((bits >> 23) & 0xFFu) == 0xFFu && mantissa != 0
                                      ? 0x0200u
                                      : 0u;
        return static_cast<std::uint16_t>(sign | 0x7C00u | nan);
    }
    if (exponent <= 0)
    {
        if (exponent < -10)
            return static_cast<std::uint16_t>(sign);
        // Subnormal: shift the implicit leading bit in, then round.
        mantissa |= 0x00800000u;
        const std::uint32_t shift = static_cast<std::uint32_t>(14 - exponent);
        const std::uint32_t rounded = mantissa >> shift;
        const std::uint32_t remainder = mantissa & ((1u << shift) - 1u);
        const std::uint32_t half = 1u << (shift - 1u);
        std::uint32_t result = rounded;
        if (remainder > half || (remainder == half && (rounded & 1u)))
            ++result;
        return static_cast<std::uint16_t>(sign | result);
    }

    std::uint32_t result = (static_cast<std::uint32_t>(exponent) << 10)
                         | (mantissa >> 13);
    const std::uint32_t remainder = mantissa & 0x1FFFu;
    if (remainder > 0x1000u || (remainder == 0x1000u && (result & 1u)))
        ++result;  // carries into the exponent correctly by construction
    return static_cast<std::uint16_t>(sign | result);
}

[[nodiscard]] inline float HalfToFloat(std::uint16_t value)
{
    const std::uint32_t sign = (static_cast<std::uint32_t>(value) & 0x8000u) << 16;
    const std::uint32_t exponent = (value >> 10) & 0x1Fu;
    const std::uint32_t mantissa = value & 0x03FFu;

    if (exponent == 0)
    {
        if (mantissa == 0)
            return std::bit_cast<float>(sign);
        // Subnormal half: renormalize into a float exponent.
        const int shift = std::countl_zero(mantissa) - 21;
        const std::uint32_t normalized = (mantissa << shift) & 0x03FFu;
        const std::uint32_t exp32 = static_cast<std::uint32_t>(127 - 15 - shift + 1);
        return std::bit_cast<float>(sign | (exp32 << 23) | (normalized << 13));
    }
    if (exponent == 31)
        return std::bit_cast<float>(sign | 0x7F800000u | (mantissa << 13));

    const std::uint32_t exp32 = exponent - 15 + 127;
    return std::bit_cast<float>(sign | (exp32 << 23) | (mantissa << 13));
}
