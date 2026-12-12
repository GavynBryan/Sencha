#pragma once

#include <iosfwd>
#include <optional>
#include <span>
#include <vector>

#include <math/Vec.h>

// Infinite 3D float plane: Dot(Normal, P) + D = 0.
struct Plane
{
	Vec3d Normal = Vec3d::Up();
	float D = 0.0f;

	Plane() = default;
	Plane(const Vec3d& normal, float d);

	static Plane FromNormalAndDistance(const Vec3d& normal, float d);
	static Plane FromNormalAndPoint(const Vec3d& normal, const Vec3d& point);

	float SignedDistanceTo(const Vec3d& point) const;
	Plane Normalized() const;
	Vec3d ClosestPoint(const Vec3d& point) const;

	bool operator==(const Plane& other) const;
	bool NearlyEquals(const Plane& other, float epsilon = 1e-6f) const;
};

std::ostream& operator<<(std::ostream& os, const Plane& plane);

// The one point on all three planes; nullopt when two are parallel or all three
// share a line, judged by the triple product of the normals against `epsilon`.
[[nodiscard]] std::optional<Vec3d> IntersectPlanes(const Plane& a, const Plane& b, const Plane& c,
                                                   float epsilon = 1e-6f);

// The part of a convex, planar polygon on the plane's front, where
// SignedDistanceTo is not negative, its boundary included, in the polygon's
// winding; empty when none of it is.
[[nodiscard]] std::vector<Vec3d> ClipConvexPolygon(std::span<const Vec3d> polygon, const Plane& plane);

using Planef = Plane;
