#pragma once

#include <math/Vec.h>

#include <cstdint>

// The brightest channel three 9-bit mantissas under one 5-bit exponent hold.
inline constexpr float kRgb9e5Max = 65408.0f;

// A linear colour in the bit layout of VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, clamped to [0, kRgb9e5Max].
[[nodiscard]] std::uint32_t EncodeRgb9e5(const Vec3d& color);
[[nodiscard]] Vec3d DecodeRgb9e5(std::uint32_t packed);
