#pragma once

#include <math/geometry/3d/Aabb3d.h>

#include <array>
#include <cstddef>

// Each bit of a corner's index is the side of one axis it is on, X first, so two corners that share an edge differ
// in one bit.
[[nodiscard]] inline std::array<Vec3d, 8> CornersOf(const Aabb3d& box)
{
    std::array<Vec3d, 8> corners;
    for (std::size_t sides = 0; sides < corners.size(); ++sides)
        corners[sides] = Vec3d((sides & 1u) != 0 ? box.Max.X : box.Min.X, (sides & 2u) != 0 ? box.Max.Y : box.Min.Y,
                               (sides & 4u) != 0 ? box.Max.Z : box.Min.Z);
    return corners;
}
