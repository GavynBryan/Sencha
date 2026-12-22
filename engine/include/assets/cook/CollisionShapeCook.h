#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <math/Vec.h>

//=============================================================================
// Collision-shape cook (dev-only, SENCHA_ENABLE_COOK). Pure: no logging, no
// threads, no disk. Bakes a triangle soup into a pre-baked Jolt collision-shape
// blob, the form a .scol carries and the runtime restores directly (no load-time BVH build).
//
// Backend-free signature (positions + indices), so DocumentCook stays Jolt-free
// while feeding the same brush triangles it bakes into the render mesh.
//=============================================================================

// positions: triangle corners; indices: 3 per triangle into positions. Returns
// the serialized shape, or empty with `error` set on a degenerate/empty mesh.
// triangleSurfaces: one index below kMaxSurfacesOfMesh per triangle, or none at all;
// CollisionShapeCache::LoadBlob is told what they mean.
[[nodiscard]] std::vector<std::byte> BakeCollisionBlob(
    std::span<const Vec3d> positions,
    std::span<const uint32_t> indices,
    std::span<const std::uint8_t> triangleSurfaces = {},
    std::string* error = nullptr);

// The convex hull of `points` as outward triangles, each corner a bit copy of
// an input point. Empty with `error` set when the points enclose no volume
// (fewer than four, or all on one plane or line).
[[nodiscard]] std::vector<Vec3d> CookConvexHullTriangles(
    std::span<const Vec3d> points,
    std::string* error = nullptr);
