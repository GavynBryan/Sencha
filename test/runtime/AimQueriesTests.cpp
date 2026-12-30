#include <gtest/gtest.h>

#include <controller/AimQueries.h>
#include <ecs/World.h>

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

TEST(AimQueries, ATurnIsAllOrNoneOfItAtTheEndsAndGoesStraightThereWhereNoWayRoundIsShorter)
{
    World world;
    const AimQueries aim(world);
    const Vec3d from(0.0f, 0.0f, -2.0f);
    EXPECT_NEAR(aim.TurnedToward(from, Vec3d(1.0f, 0.0f, 0.0f), 0.0f)->Z, -1.0f, 1e-6f);
    EXPECT_NEAR(aim.TurnedToward(from, Vec3d(1.0f, 0.0f, 0.0f), 1.0f)->X, 1.0f, 1e-6f);
    EXPECT_NEAR(aim.TurnedToward(from, Vec3d(0.0f, 0.0f, 1.0f), 0.5f)->Z, 1.0f, 1e-6f);
    EXPECT_FALSE(aim.TurnedToward(Vec3d::Zero(), from, 0.5f).has_value());
}
