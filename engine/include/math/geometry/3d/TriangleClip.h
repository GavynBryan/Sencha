#pragma once

#include <math/Vec.h>

#include <span>
#include <vector>

struct Aabb3d;
struct ApertureFrame;
struct Plane;

// Triangle lists hold three positions per triangle. Each function clips every
// triangle by convex regions and returns the pieces it keeps as triangles, in
// their winding. A piece lying on a boundary is kept once.

[[nodiscard]] std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Aabb3d& box);

// The parts on the plane's front, where SignedDistanceTo is not negative.
[[nodiscard]] std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Plane& plane);

// Everything behind the aperture's plane inside its rectangle's prism removed;
// what lies on the plane or on the prism's sides is kept.
[[nodiscard]] std::vector<Vec3d> CutTrianglesBehindAperture(std::span<const Vec3d> triangles,
                                                            const ApertureFrame& frame);
