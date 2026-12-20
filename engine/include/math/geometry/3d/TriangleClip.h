#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>

#include <span>
#include <vector>

struct Aabb3d;
struct Plane;

// Triangle lists hold three positions per triangle. Each function clips every
// triangle by convex regions and returns the pieces it keeps as triangles, in
// their winding. A piece lying on a boundary is kept once.

[[nodiscard]] std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Aabb3d& box);

// The parts on the plane's front, where SignedDistanceTo is not negative.
[[nodiscard]] std::vector<Vec3d> ClipTriangles(std::span<const Vec3d> triangles, const Plane& plane);

// The parts on the plane's front, without any piece that comes no farther than `flush` from it.
[[nodiscard]] std::vector<Vec3d> ClipTrianglesClearOf(std::span<const Vec3d> triangles, const Plane& plane, float flush);

struct ApertureCut
{
    ApertureFrame Opening;
    // The opening cut in the wall the aperture is set on: the same plane, with a rectangle of its own.
    ApertureFrame WallOpening;
    // Metres from the plane within which a face along it is that wall.
    float Flush = 0.0f;
    // Metres past a side of either rectangle's prism within which a face along the side is inside it.
    float OnASide = 0.0f;
};

// Everything behind the aperture's plane inside its rectangle's prism removed, and the wall it is set
// on cut to its own opening.
[[nodiscard]] std::vector<Vec3d> CutTrianglesAtAperture(std::span<const Vec3d> triangles, const ApertureCut& cut);
