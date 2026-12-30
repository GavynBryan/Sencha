#include <gtest/gtest.h>

#include <controller/AimQueries.h>
#include <ecs/World.h>
#include <math/Angle.h>

#include <cmath>

TEST(AimQueries, ADirectionAskedOfItsOwnLastAnswerTrailsTheOneItIsTurnedToward)
{
    World world;
    const AimQueries aim(world);
    const Vec3d goal(1.0f, 0.0f, 0.0f);
    Vec3d trailing(0.0f, 0.0f, -1.0f);
    float before = trailing.Dot(goal);
    for (int tick = 0; tick < 10; ++tick)
    {
        trailing = *aim.TurnedToward(trailing, goal, 0.2f);
        EXPECT_NEAR(trailing.Magnitude(), 1.0f, 1e-5f);
        EXPECT_GT(trailing.Dot(goal), before);
        before = trailing.Dot(goal);
    }
    EXPECT_GT(before, 0.98f) << "most of the way in a sixth of a second";
    EXPECT_LT(before, 1.0f);
}

TEST(AimQueries, ATurnIsAllOrNoneOfItAtTheEndsAndAsMuchOfTheAngleBetween)
{
    World world;
    const AimQueries aim(world);
    const Vec3d from(0.0f, 0.0f, -2.0f);
    EXPECT_NEAR(aim.TurnedToward(from, Vec3d(1.0f, 0.0f, 0.0f), 0.0f)->Z, -1.0f, 1e-6f);
    EXPECT_NEAR(aim.TurnedToward(from, Vec3d(1.0f, 0.0f, 0.0f), 1.0f)->X, 1.0f, 1e-6f);
    const auto turned = [&](const Vec3d& toward) {
        return ToDegrees(std::acos(aim.TurnedToward(from, toward, 0.2f)->Dot(Vec3d(0.0f, 0.0f, -1.0f))));
    };
    EXPECT_NEAR(turned(Vec3d(1.0f, 0.0f, 0.0f)), 18.0f, 0.05f);
    EXPECT_NEAR(turned(Vec3d(std::sin(ToRadians(170.0f)), 0.0f, -std::cos(ToRadians(170.0f)))), 34.0f, 0.05f);
    EXPECT_NEAR(turned(Vec3d(0.0f, 0.0f, 1.0f)), 36.0f, 0.05f) << "one way round or the other, and never stuck";
    EXPECT_FALSE(aim.TurnedToward(Vec3d::Zero(), from, 0.5f).has_value());
}
