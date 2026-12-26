#pragma once

#include <math/Vec.h>

#include <cstdint>

// A colour laid over a mesh's own, and light added to it: docs/renderer/mesh-tints.md.
struct MeshTint
{
    // Linear, multiplied by Coverage already.
    Vec3d Covering = Vec3d::Zero();
    float Coverage = 0.0f;
    Vec3d Glow = Vec3d::Zero();

    [[nodiscard]] static MeshTint Of(const Vec3d& color, float amount, float glow);

    friend bool operator==(const MeshTint&, const MeshTint&) = default;
};

[[nodiscard]] MeshTint ScaledTint(const MeshTint& tint, float scale);
[[nodiscard]] MeshTint TintBetween(const MeshTint& from, const MeshTint& to, float t);
[[nodiscard]] MeshTint TintOver(const MeshTint& upper, const MeshTint& lower);

// As a draw carries it: a PackColor and an EncodeRgb9e5, both 0 for no tint.
struct PackedMeshTint
{
    std::uint32_t Covering = 0;
    std::uint32_t Glow = 0;

    friend bool operator==(const PackedMeshTint&, const PackedMeshTint&) = default;
};

[[nodiscard]] PackedMeshTint Packed(const MeshTint& tint);
