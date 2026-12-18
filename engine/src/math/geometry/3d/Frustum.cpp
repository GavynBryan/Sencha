#include <math/geometry/3d/Frustum.h>

#include <math/ClipDepth.h>

#include <ostream>

Plane Frustum::KeepingAtLeast(const Mat4& viewProjection, int axis, float bound)
{
	// clip[axis] / clip.w >= bound, as a half-space: clip[axis] - bound * clip.w >= 0.
	const Mat4& vp = viewProjection;
	const Vec3d normal(vp[axis][0] - bound * vp[3][0], vp[axis][1] - bound * vp[3][1],
	                   vp[axis][2] - bound * vp[3][2]);
	return Plane(normal, vp[axis][3] - bound * vp[3][3]).Normalized();
}

Plane Frustum::KeepingAtMost(const Mat4& viewProjection, int axis, float bound)
{
	const Plane atLeast = KeepingAtLeast(viewProjection, axis, bound);
	return Plane(-atLeast.Normal, -atLeast.D);
}

Frustum Frustum::FromViewProjection(const Mat4& vp)
{
	Frustum f;
	f.Planes[Left] = KeepingAtLeast(vp, 0, -1.0f);
	f.Planes[Right] = KeepingAtMost(vp, 0, 1.0f);
	f.Planes[Bottom] = KeepingAtLeast(vp, 1, -1.0f);
	f.Planes[Top] = KeepingAtMost(vp, 1, 1.0f);
	f.Planes[Near] = KeepingAtMost(vp, 2, kNearPlaneDepth);
	f.Planes[Far] = KeepingAtLeast(vp, 2, kFarPlaneDepth);
	return f;
}

bool Frustum::ContainsPoint(const Vec3d& point) const
{
	for (int i = 0; i < PlaneCount; ++i)
	{
		if (Planes[i].SignedDistanceTo(point) < 0.0f)
			return false;
	}
	return true;
}

bool Frustum::IntersectsSphere(const Sphere& sphere) const
{
	for (int i = 0; i < PlaneCount; ++i)
	{
		if (Planes[i].SignedDistanceTo(sphere.Center) < -sphere.Radius)
			return false;
	}
	return true;
}

bool Frustum::IntersectsAabb(const Aabb3d& box) const
{
	for (int i = 0; i < PlaneCount; ++i)
	{
		Vec3d pVertex;
		for (int axis = 0; axis < 3; ++axis)
		{
			pVertex[axis] = (Planes[i].Normal[axis] >= 0.0f)
				? box.Max[axis]
				: box.Min[axis];
		}

		if (Planes[i].SignedDistanceTo(pVertex) < 0.0f)
			return false;
	}
	return true;
}

std::ostream& operator<<(std::ostream& os, const Frustum& frustum)
{
	os << "{Frustum: [";
	const char* names[] = { "Left", "Right", "Bottom", "Top", "Near", "Far" };
	for (int i = 0; i < Frustum::PlaneCount; ++i)
	{
		if (i > 0) os << ", ";
		os << names[i] << ": " << frustum.Planes[i];
	}
	os << "]}";
	return os;
}
