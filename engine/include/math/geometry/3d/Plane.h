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

// What is left of a direction once its part along a plane's unit normal is taken out.
[[nodiscard]] inline Vec3d ProjectOntoPlane(const Vec3d& direction, const Vec3d& unitNormal)
{
	return direction - unitNormal * direction.Dot(unitNormal);
}

// The one point on all three planes; nullopt when two are parallel or all three
// share a line, judged by the triple product of the normals against `epsilon`.
[[nodiscard]] std::optional<Vec3d> IntersectPlanes(const Plane& a, const Plane& b, const Plane& c,
                                                   float epsilon = 1e-6f);

// The part of a convex, planar polygon on the plane's front, where
// SignedDistanceTo is not negative, its boundary included, in the polygon's
// winding; empty when none of it is.
[[nodiscard]] std::vector<Vec3d> ClipConvexPolygon(std::span<const Vec3d> polygon, const Plane& plane);

using Planef = Plane;

// A plane's own 2D frame through `Origin`: U and V span the plane and U x V is
// the normal. U comes from the world axis least aligned with the normal (X,
// unless the normal is nearly X), so one normal always gets the same frame.
// The normal must be unit length.
template <typename T>
struct PlaneFrameT
{
	Vec<3, T> Origin{};
	Vec<3, T> U{};
	Vec<3, T> V{};

	explicit PlaneFrameT(const Vec<3, T>& normal, const Vec<3, T>& origin = {})
		: Origin(origin)
	{
		const T x = normal.X < T(0) ? -normal.X : normal.X;
		const Vec<3, T> seed = x < T(0.9) ? Vec<3, T>{ T(1), T(0), T(0) } : Vec<3, T>{ T(0), T(1), T(0) };
		U = normal.Cross(seed).Normalized();
		V = normal.Cross(U);
	}

	[[nodiscard]] Vec<2, T> To(const Vec<3, T>& point) const
	{
		const Vec<3, T> d = point - Origin;
		return { d.Dot(U), d.Dot(V) };
	}
	[[nodiscard]] Vec<3, T> From(const Vec<2, T>& point) const { return Origin + U * point.X + V * point.Y; }
};

using PlaneFrame = PlaneFrameT<float>;
using PlaneFramed = PlaneFrameT<double>;
