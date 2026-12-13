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

// The matrix a clipped variant reads: an affine `world` with `plane` in its bottom row.
[[nodiscard]] Mat4 InstanceWorldWithClipPlane(const Mat4& world, const std::optional<Plane>& plane);
