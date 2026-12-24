#include <math/geometry/3d/SlideAlongPlanes.h>

#include <math/Angle.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace
{
// Of a wall that faces back towards -X, turned about up.
Vec3d WallTurned(float degrees)
{
    return Vec3d(-std::cos(ToRadians(degrees)), 0.0f, std::sin(ToRadians(degrees)));
}

void ExpectNear(const Vec3d& a, const Vec3d& b)
{
    EXPECT_LT(Vec3d::Distance(a, b), 1.0e-4f) << a.X << " " << a.Y << " " << a.Z;
}
const Vec3d kFloor(0.0f, 1.0f, 0.0f);
} // namespace

TEST(SlideAlongPlanes, WhatNothingHoldsIsLeftAsItIs)
{
    const Vec3d motion(-1.0f, 2.0f, 3.0f);
    EXPECT_EQ(SlideAlongPlanes(motion, {}), motion);
    const std::array normals{ kFloor, WallTurned(0.0f) };
    EXPECT_EQ(SlideAlongPlanes(motion, normals), motion);
}

TEST(SlideAlongPlanes, OnePlaneTakesThePartIntoIt)
{
    const std::array normals{ kFloor };
    ExpectNear(SlideAlongPlanes(Vec3d(3.0f, -4.0f, 1.0f), normals), Vec3d(3.0f, 0.0f, 1.0f));
}

TEST(SlideAlongPlanes, TwoPlanesLeaveTheEdgeBetweenThem)
{
    const std::array normals{ kFloor, WallTurned(0.0f) };
    ExpectNear(SlideAlongPlanes(Vec3d(3.0f, -4.0f, 1.0f), normals), Vec3d(0.0f, 0.0f, 1.0f));
}

TEST(SlideAlongPlanes, ACornerOfAnyWidthStopsWhatGoesStraightIntoIt)
{
    for (const float halfTurned : { 10.0f, 30.0f, 45.0f, 60.0f, 80.0f })
    {
        SCOPED_TRACE(halfTurned);
        const std::array normals{ WallTurned(halfTurned), kFloor, WallTurned(-halfTurned) };
        ExpectNear(SlideAlongPlanes(Vec3d(5.0f, 0.0f, 0.0f), normals), Vec3d::Zero());
    }
}

// Any order of the planes gives the same answer, which goes into none, and nothing nearer to the motion does.
TEST(SlideAlongPlanes, ItIsTheNearestInWhateverOrder)
{
    std::array normals{ kFloor, WallTurned(30.0f), WallTurned(-30.0f), WallTurned(75.0f) };
    std::ranges::sort(normals, {}, &Vec3d::Z);
    for (int step = 0; step < 72; ++step)
    {
        const float turn = ToRadians(5.0f * static_cast<float>(step));
        const Vec3d motion(std::cos(turn), -0.3f, std::sin(turn));
        const Vec3d along = SlideAlongPlanes(motion, normals);
        for (const Vec3d& normal : normals)
            EXPECT_GE(along.Dot(normal), -2.0e-4f);
        EXPECT_NEAR(along.Dot(motion), along.SqrMagnitude(), 2.0e-4f) << "what was taken is square to what is left";

        auto turned = normals;
        std::ranges::reverse(turned);
        ExpectNear(SlideAlongPlanes(motion, turned), along);
        for (int other = 0; other < 72; ++other)
        {
            const float way = ToRadians(5.0f * static_cast<float>(other));
            const Vec3d candidate = Vec3d(std::cos(way), 0.0f, std::sin(way)) * along.Magnitude();
            if (std::ranges::all_of(normals, [&](const Vec3d& normal) { return candidate.Dot(normal) >= 0.0f; }))
            {
                EXPECT_GE(Vec3d::Distance(candidate, motion) + 1.0e-3f, Vec3d::Distance(along, motion));
            }
        }
    }
}
