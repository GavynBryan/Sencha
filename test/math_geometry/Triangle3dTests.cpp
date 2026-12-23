#include <math/geometry/3d/Triangle3d.h>

#include <gtest/gtest.h>

TEST(Triangle3d, MeetsABoxItCrossesWithNoCornerInside)
{
    const Aabb3d box({ 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f });
    EXPECT_TRUE(TriangleMeetsBounds({ { -9.0f, 0.5f, -9.0f }, { 9.0f, 0.5f, -9.0f }, { 0.0f, 0.5f, 30.0f } }, box));
    EXPECT_TRUE(TriangleMeetsBounds({ { 0.4f, 0.4f, 0.4f }, { 0.5f, 0.4f, 0.4f }, { 0.4f, 0.5f, 0.4f } }, box));
    EXPECT_TRUE(TriangleMeetsBounds({ { 1.0f, 0.2f, 0.2f }, { 1.0f, 0.8f, 0.2f }, { 1.0f, 0.2f, 0.8f } }, box));
}

TEST(Triangle3d, MissesABoxItsBoundsOverlap)
{
    const Aabb3d box({ 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f });
    // Passes the corner at (1, 1), first by its plane and then by an edge alone.
    EXPECT_FALSE(TriangleMeetsBounds({ { 0.5f, 2.0f, -5.0f }, { 2.0f, 0.5f, -5.0f }, { 1.25f, 1.25f, 9.0f } }, box));
    EXPECT_FALSE(TriangleMeetsBounds({ { 0.5f, 1.7f, 0.5f }, { 1.7f, 0.5f, 0.5f }, { 2.0f, 2.0f, 0.5f } }, box));
}

TEST(Triangle3d, NearestPointIsOnTheFaceAnEdgeOrACorner)
{
    const Triangle3d triangle{ { 0.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f }, { 0.0f, 2.0f, 0.0f } };
    const auto expectNear = [&](const Vec3d& point, const Vec3d& nearest)
    { EXPECT_LT(Vec3d::Distance(NearestPointOnTriangle(point, triangle), nearest), 1e-5f); };
    expectNear({ 0.5f, 0.5f, 3.0f }, { 0.5f, 0.5f, 0.0f });
    expectNear({ 1.0f, -4.0f, 1.0f }, { 1.0f, 0.0f, 0.0f });
    expectNear({ 2.0f, 2.0f, 0.0f }, { 1.0f, 1.0f, 0.0f });
    expectNear({ -1.0f, 5.0f, 0.0f }, { 0.0f, 2.0f, 0.0f });
}
