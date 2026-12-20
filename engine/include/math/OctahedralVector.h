#pragma once

#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

// Either side of an axis's middle, so that -1, 0 and 1 all come back exactly.
inline constexpr float kOctahedralSteps = 2047.0f;

// A direction of any length folded onto an octahedron as two 12-bit coordinates in the low 24
// bits, x lowest; it comes back within a twentieth of a degree, and zero as +Z. OctahedralUnit in
// particle_billboard.vert.glsl reads it.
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
    const auto steps = [](float value) {
        return static_cast<std::uint32_t>((std::clamp(value, -1.0f, 1.0f) + 1.0f) * kOctahedralSteps + 0.5f);
    };
    return steps(u) | steps(v) << 12;
}

[[nodiscard]] inline Vec3d UnpackOctahedral(std::uint32_t packed)
{
    const auto unit = [](std::uint32_t steps) {
        return static_cast<float>(steps & 0xFFFu) / kOctahedralSteps - 1.0f;
    };
    Vec3d n(unit(packed), unit(packed >> 12), 0.0f);
    n.Z = 1.0f - std::abs(n.X) - std::abs(n.Y);
    const float fold = std::max(-n.Z, 0.0f);
    n.X += n.X >= 0.0f ? -fold : fold;
    n.Y += n.Y >= 0.0f ? -fold : fold;
    return n.Normalized();
}
