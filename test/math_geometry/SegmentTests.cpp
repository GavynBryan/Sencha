#include <gtest/gtest.h>
#include <math/geometry/Segment.h>

TEST(Segment, ClosestTClampsToTheEnds)
{
	const Vec3d a{ 0, 0, 0 };
	const Vec3d b{ 4, 0, 0 };
	EXPECT_FLOAT_EQ(SegmentClosestT(Vec3d{ 1, 3, 0 }, a, b), 0.25f);
	EXPECT_FLOAT_EQ(SegmentClosestT(Vec3d{ -2, 1, 0 }, a, b), 0.0f);
	EXPECT_FLOAT_EQ(SegmentClosestT(Vec3d{ 9, 1, 0 }, a, b), 1.0f);
	EXPECT_FLOAT_EQ(SegmentClosestT(Vec3d{ 9, 1, 0 }, a, a), 0.0f) << "a segment with no length";
}

TEST(Segment, SqrDistanceIsToTheNearestPointInAnyDimension)
{
	EXPECT_FLOAT_EQ(SqrDistanceToSegment(Vec3d{ 1, 3, 0 }, Vec3d{ 0, 0, 0 }, Vec3d{ 4, 0, 0 }), 9.0f);
	EXPECT_FLOAT_EQ(SqrDistanceToSegment(Vec2d{ 7, 4 }, Vec2d{ 0, 0 }, Vec2d{ 4, 0 }), 25.0f) << "past b, to b";
	EXPECT_DOUBLE_EQ(SqrDistanceToSegment(Vec3dd{ 2, 0, 2 }, Vec3dd{ 0, 0, 0 }, Vec3dd{ 4, 0, 0 }), 4.0);
}
