#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

// A direction of any length folded onto an octahedron as two 16-bit signed
// normalized coordinates, x in the low half, as GLSL's unpackSnorm2x16 reads
// them; it comes back within a hundredth of a degree, and zero as +Z.
[[nodiscard]] inline std::uint32_t PackOctahedral(const Vec3d& direction)
{
    // Selects rather than branches: extraction packs one per moving particle,
    // whose signs a branch predictor cannot guess.
    const float sum = std::abs(direction.X) + std::abs(direction.Y) + std::abs(direction.Z);
    const float scale = sum > 0.0f ? 1.0f / sum : 0.0f;
    const float x = direction.X * scale;
    const float y = direction.Y * scale;
    const bool lower = direction.Z < 0.0f;
    const float u = lower ? (1.0f - std::abs(y)) * std::copysign(1.0f, x) : x;
    const float v = lower ? (1.0f - std::abs(x)) * std::copysign(1.0f, y) : y;
    const auto snorm = [](float value) {
        const float scaled = std::clamp(value, -1.0f, 1.0f) * 32767.0f;
        return static_cast<std::uint32_t>(
            static_cast<std::uint16_t>(static_cast<std::int16_t>(scaled + std::copysign(0.5f, scaled))));
    };
    return snorm(u) | snorm(v) << 16;
}

[[nodiscard]] inline Vec3d UnpackOctahedral(std::uint32_t packed)
{
    const auto unit = [](std::uint32_t half) {
        return std::max(static_cast<float>(static_cast<std::int16_t>(half & 0xFFFFu)) / 32767.0f, -1.0f);
    };
    Vec3d n(unit(packed), unit(packed >> 16), 0.0f);
    n.Z = 1.0f - std::abs(n.X) - std::abs(n.Y);
    const float fold = std::max(-n.Z, 0.0f);
    n.X += n.X >= 0.0f ? -fold : fold;
    n.Y += n.Y >= 0.0f ? -fold : fold;
    return n.Normalized();
}
