#pragma once

#include <math/Vec.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Shapes built ahead of time, for tools that hand them to the runtime later. The
// physics library stays behind these signatures.

// The bytes EncodeCollisionFile wraps and CollisionShapeCache::LoadBlob restores.
// indices: three per triangle, each into positions. triangleSurfaces: one index below
// kMaxSurfacesOfMesh (physics/PhysicsTypes.h) per triangle; a triangle past its end has 0.
// Corners are shared only at equal positions. Empty with `error` set when no shape can be made.
[[nodiscard]] std::vector<std::byte> BuildTriangleMeshBlob(std::span<const Vec3d> positions,
                                                           std::span<const std::uint32_t> indices,
                                                           std::span<const std::uint8_t> triangleSurfaces,
                                                           std::string* error = nullptr);

// The convex hull of `points` as outward triangles, each corner a bit copy of an input point.
// Empty with `error` set when the points enclose no volume.
[[nodiscard]] std::vector<Vec3d> ConvexHullTriangles(std::span<const Vec3d> points, std::string* error = nullptr);
