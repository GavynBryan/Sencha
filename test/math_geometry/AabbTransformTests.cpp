// A transformed box is bit for bit the box of its transformed corners.

#include <gtest/gtest.h>

#include <math/geometry/3d/AabbTransform.h>
#include <math/geometry/3d/Transform3d.h>

#include <random>

namespace
{
	Aabb3d BoxOfCorners(const Aabb3d& local, const Mat4& world)
	{
		Aabb3d box = Aabb3d::Empty();
		for (int corner = 0; corner < 8; ++corner)
			box.ExpandToInclude(world.TransformPoint(Vec3d(
				(corner & 1) != 0 ? local.Max.X : local.Min.X,
				(corner & 2) != 0 ? local.Max.Y : local.Min.Y,
				(corner & 4) != 0 ? local.Max.Z : local.Min.Z)));
		return box;
	}
}

TEST(AabbTransform, IsExactlyTheBoxOfTheEightTransformedCorners)
{
	std::mt19937 random(11);
	std::uniform_real_distribution<float> place(-500.0f, 500.0f);
	std::uniform_real_distribution<float> size(0.0f, 4.0f);
	std::uniform_real_distribution<float> angle(-3.0f, 3.0f);
	std::uniform_real_distribution<float> scale(-2.0f, 2.0f);
	for (int trial = 0; trial < 2000; ++trial)
	{
		const Vec3d min(place(random) * 0.01f, place(random) * 0.01f, place(random) * 0.01f);
		const Aabb3d local(min, min + Vec3d(size(random), size(random), size(random)));
		const Mat4 world = Transform3f(Vec3d(place(random), place(random), place(random)),
			Quatf::FromPitchYawRoll(angle(random), angle(random), angle(random)),
			Vec3d(scale(random), scale(random), scale(random))).ToMat4();
		ASSERT_EQ(TransformAabb(local, world), BoxOfCorners(local, world)) << "trial " << trial;
	}
}
