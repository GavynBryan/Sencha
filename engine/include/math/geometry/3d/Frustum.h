#pragma once

#include <iosfwd>

#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/Sphere.h>
#include <math/Mat.h>

// Six-plane float frustum for culling and containment tests.
struct Frustum
{
	static constexpr int PlaneCount = 6;

	enum Side { Left = 0, Right, Bottom, Top, Near, Far };

	Plane Planes[PlaneCount];

	Frustum() = default;

	static Frustum FromViewProjection(const Mat4& vp);

	// The world plane whose positive side holds the points a clip coordinate (0 x, 1 y, 2 depth,
	// over w) is at least, or at most, `bound` for.
	static Plane KeepingAtLeast(const Mat4& viewProjection, int axis, float bound);
	static Plane KeepingAtMost(const Mat4& viewProjection, int axis, float bound);

	bool ContainsPoint(const Vec3d& point) const;
	bool IntersectsSphere(const Sphere& sphere) const;
	bool IntersectsAabb(const Aabb3d& box) const;
};

std::ostream& operator<<(std::ostream& os, const Frustum& frustum);

using Frustumf = Frustum;
