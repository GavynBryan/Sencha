#pragma once

#include <math/Vec.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// A level's collision from its triangles: what a .scol carries, with each face
// laid twice kept once, as the first of the two. Empty with `error` set when no shape
// can be made. Parameters are BuildTriangleMeshBlob's (physics/CollisionShapeBuild.h).
[[nodiscard]] std::vector<std::byte> BakeCollisionBlob(
    std::span<const Vec3d> positions,
    std::span<const uint32_t> indices,
    std::span<const std::uint8_t> triangleSurfaces = {},
    std::string* error = nullptr);
