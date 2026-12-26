#include <math/geometry/3d/LongestAxis.h>

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace
{
std::vector<Vec3d> Rod(const Vec3d& along, const Vec3d& across, const Vec3d& at)
{
    std::vector<Vec3d> points;
    for (int step = -10; step <= 10; ++step)
        for (const float side : { -1.0f, 1.0f })
            points.push_back(at + along * (static_cast<float>(step) * 0.1f) + across * (side * 0.2f));
    return points;
}
} // namespace

TEST(LongestAxis, IsTheOneThePointsRunAlongWhereverTheyAre)
{
    const Vec3d along = Vec3d(1.0f, 2.0f, -0.5f).Normalized();
    const Vec3d across = along.Cross(Vec3d::Up()).Normalized();
    const Vec3d found = LongestAxisOf(Rod(along, across, { 40.0f, -3.0f, 7.0f }));
    EXPECT_NEAR(std::abs(found.Dot(along)), 1.0f, 1e-4f);
}

TEST(LongestAxis, IsUpWhereThePointsAreNotSpread)
{
    EXPECT_EQ(LongestAxisOf({}), Vec3d::Up());
    const std::vector<Vec3d> one{ Vec3d(3.0f, 1.0f, 2.0f) };
    EXPECT_EQ(LongestAxisOf(one), Vec3d::Up());
}
