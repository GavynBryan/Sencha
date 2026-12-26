#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

[[nodiscard]] inline std::uint32_t UnitByte(float value)
{
    const float unit = value > 0.0f ? std::min(value, 1.0f) : 0.0f; // not a number is 0
    return static_cast<std::uint32_t>(unit * 255.0f + 0.5f);
}

// Red lowest and alpha highest, a colour channel as its square root so that dark steps stay
// fine. A shader reads it with unpackUnorm4x8 and squares the colour.
[[nodiscard]] inline std::uint32_t PackColor(const Vec3d& color, float alpha)
{
    const auto channel = [](float value) { return UnitByte(std::sqrt(std::max(value, 0.0f))); };
    return channel(color.X) | channel(color.Y) << 8 | channel(color.Z) << 16 | UnitByte(alpha) << 24;
}
