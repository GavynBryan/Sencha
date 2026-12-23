#include "../support/BoxTriangles.h"

#include <math/spatial/TriangleBvh.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
    TriangleBvh BoxesFrom(const std::vector<Aabb3d>& boxes)
    {
        std::vector<Triangle3d> triangles;
        for (const Aabb3d& box : boxes)
            AppendBox(triangles, box.Min, box.Max, true);
        TriangleBvh bvh;
        bvh.Build(std::move(triangles));
        return bvh;
    }
}

TEST(TriangleBvh, CrossingsAreEachSurfaceOnceNearestFirst)
{
    const TriangleBvh bvh = BoxesFrom({ { { 4.0f, 0.0f, 0.0f }, { 5.0f, 2.0f, 2.0f } },
                                        { { 1.0f, 0.0f, 0.0f }, { 2.0f, 2.0f, 2.0f } } });
    // Along the middle, where the two triangles of each face share their edge.
    for (const Vec3d& start : { Vec3d(0.0f, 1.0f, 1.0f), Vec3d(0.0f, 0.4f, 1.3f) })
    {
        std::vector<TriangleBvhCrossing> crossings;
        bvh.AppendCrossings(start, start + Vec3d(10.0f, 0.0f, 0.0f), crossings);
        ASSERT_EQ(crossings.size(), 4u);
        for (std::size_t i = 0; i < crossings.size(); ++i)
        {
            EXPECT_NEAR(crossings[i].T, std::vector({ 0.1, 0.2, 0.4, 0.5 })[i], 1e-6);
            EXPECT_EQ(crossings[i].Backface, i % 2 == 1);
        }
    }
}

TEST(TriangleBvh, CrossingsCountEachOfTwoSolidsWithOneFace)
{
    const TriangleBvh bvh = BoxesFrom({ { { 1.0f, 0.0f, 0.0f }, { 2.0f, 2.0f, 2.0f } },
                                        { { 1.0f, 0.0f, 0.0f }, { 3.0f, 2.0f, 2.0f } } });
    std::vector<TriangleBvhCrossing> crossings;
    bvh.AppendCrossings({ 0.0f, 0.4f, 1.3f }, { 10.0f, 0.4f, 1.3f }, crossings);
    EXPECT_EQ(crossings.size(), 4u);
}

TEST(TriangleBvh, AirSegmentsSeeWhatIsNearTheirEndsWhateverTheirLength)
{
    // A wall two millimetres from one end of half a kilometre.
    const TriangleBvh bvh = BoxesFrom({ { { 1.0f, 0.0f, 0.0f }, { 2.0f, 2.0f, 2.0f } } });
    const Vec3d near(0.998f, 1.2f, 0.7f), far(500.0f, 1.2f, 0.7f), beyond(2.002f, 1.2f, 0.7f);
    EXPECT_TRUE(bvh.AirSegmentOccluded(near, far));
    EXPECT_TRUE(bvh.AirSegmentOccluded(far, near));
    EXPECT_FALSE(bvh.AirSegmentOccluded(beyond, far));
    EXPECT_FALSE(bvh.AirSegmentOccluded(far, beyond));
    // Off a surface, but not onto one.
    const Vec3d on(2.0f, 1.2f, 0.7f);
    EXPECT_FALSE(bvh.AirSegmentOccluded(on, far));
    EXPECT_TRUE(bvh.AirSegmentOccluded(far, on));
}

TEST(TriangleBvh, DistanceToNearestReachesFacesEdgesAndCorners)
{
    const TriangleBvh bvh = BoxesFrom({ { { 0.0f, 0.0f, 0.0f }, { 2.0f, 2.0f, 2.0f } },
                                        { { 50.0f, 0.0f, 0.0f }, { 52.0f, 2.0f, 2.0f } } });
    EXPECT_NEAR(bvh.DistanceToNearest({ 1.2f, 3.0f, 0.7f }, 100.0f), 1.0f, 1e-5f);
    EXPECT_NEAR(bvh.DistanceToNearest({ 5.0f, 6.0f, 0.7f }, 100.0f), 5.0f, 1e-5f);
    EXPECT_NEAR(bvh.DistanceToNearest({ 4.0f, 4.0f, 3.0f }, 100.0f), 3.0f, 1e-5f);
    EXPECT_FLOAT_EQ(bvh.DistanceToNearest({ 26.0f, 1.0f, 1.0f }, 5.0f), 5.0f);
}
