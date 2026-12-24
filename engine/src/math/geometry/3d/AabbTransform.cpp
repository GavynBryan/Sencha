#include <math/geometry/3d/AabbTransform.h>

#include <algorithm>

Aabb3d TransformAabb(const Aabb3d& local, const Mat4& world)
{
	// On each axis the farthest corner is the one with the largest term from every
	// coordinate, so the terms are chosen one by one rather than corner by corner.
	Aabb3d result;
	for (int axis = 0; axis < 3; ++axis)
	{
		const float (&row)[4] = world.Data[axis];
		float least = 0.0f;
		float most = 0.0f;
		for (int c = 0; c < 3; ++c)
		{
			const float a = row[c] * local.Min[c];
			const float b = row[c] * local.Max[c];
			least += std::min(a, b);
			most += std::max(a, b);
		}
		result.Min[axis] = least + row[3];
		result.Max[axis] = most + row[3];
	}
	return result;
}
