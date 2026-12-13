#pragma once

#include <math/Mat.h>
#include <math/geometry/3d/Plane.h>

#include <cstddef>
#include <cstdint>
#include <optional>

class VulkanDeviceService;

// How a clipped variant drops what lies behind its plane: docs/renderer/straddling-meshes.md, "Clip method".
enum class MeshClipMethod : std::uint8_t
{
    ClipDistance,
    Discard,
};

[[nodiscard]] MeshClipMethod MeshClipMethodOf(const VulkanDeviceService* device);

// Pipeline families come unclipped and clipped, indexed by whether an item carries a plane.
inline constexpr std::size_t kClipVariantCount = 2;

[[nodiscard]] constexpr std::size_t ClipVariantOf(const std::optional<Plane>& plane)
{
    return plane.has_value() ? 1u : 0u;
}

// Whether a pass has the clipped pipeline family. Failed is final until the pass is torn down:
// a build that failed once is not retried every frame, and clipped draws are drawn whole.
enum class ClippedFamilyState : std::uint8_t
{
    NotBuilt,
    Ready,
    Failed,
};

// The plane a draw is clipped by: its own while the pass has the clipped family, else none.
[[nodiscard]] inline std::optional<Plane> DrawnClipPlane(ClippedFamilyState family, const std::optional<Plane>& plane)
{
    return family == ClippedFamilyState::Ready ? plane : std::nullopt;
}

// An affine `world` with `plane` in its bottom row: the matrix a clipped variant reads.
[[nodiscard]] Mat4 WorldWithClipPlaneInBottomRow(const Mat4& world, const Plane& plane);

// What an instance stream carries for `world`: itself unclipped, else with the plane. Inline because
// every draw in every game passes through it.
[[nodiscard]] inline Mat4 InstanceWorldWithClipPlane(const Mat4& world, const std::optional<Plane>& plane)
{
    return plane.has_value() ? WorldWithClipPlaneInBottomRow(world, *plane) : world;
}
