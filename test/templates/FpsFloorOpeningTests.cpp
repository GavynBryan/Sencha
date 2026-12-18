#include "FpsApproachWalk.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <utility>
#include <vector>

// docs/zone/links.md, "Openings in a floor", through the template's real module and input path.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsFloorOpening, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    constexpr const char* kWorld = "floor_opening";
    constexpr float kStanding = 0.92f;

    // Walks until it crosses, lets go of the keys at once, then rests long enough to land.
    Approach WalkInAndLand(std::string name, const Vec3d& start, const Hands& input)
    {
        return Approach{ .Name = std::move(name),
                         .Start = start,
                         .Input = input,
                         .LeaveFrames = 0,
                         .Return = Hands{} };
    }
}

TEST(FpsFloorOpening, ThePawnWalksOverTheRimFallsThroughAndLandsInTheHall)
{
    std::vector<Approach> approaches{
        WalkInAndLand("from the south", { 0.0f, 0.95f, -0.5f }, { .Forward = true }),
        WalkInAndLand("from the south, near the edge", { 0.7f, 0.95f, -0.5f }, { .Forward = true }),
        WalkInAndLand("from the east", { 3.0f, 0.95f, -4.0f }, { .Left = true }),
        WalkInAndLand("at a slow push", { 0.0f, 0.95f, -2.0f }, { .StickY = 0.4f }),
        WalkInAndLand("diagonally", { 2.5f, 0.95f, -1.5f }, { .Forward = true, .Left = true }),
    };
    Approach jumping = WalkInAndLand("jumping in", { 0.0f, 0.95f, -0.5f }, { .Forward = true });
    jumping.JumpFrom = 10;
    jumping.JumpTo = 14;
    approaches.push_back(jumping);

    for (const Outcome& outcome : WalkApproaches(kWorld, std::move(approaches)))
    {
        EXPECT_EQ(outcome.Crossings, 1u) << outcome.Name << ": stopped at (" << outcome.End.X << ", " << outcome.End.Y
                                         << ", " << outcome.End.Z << ")";
        EXPECT_EQ(outcome.Phase, CrossingPhase::Clear) << outcome.Name;
        EXPECT_NEAR(outcome.End.Y, kStanding, 0.05f) << outcome.Name << ": on the hall's floor";
        EXPECT_NEAR(outcome.End.X, 200.0f, 4.0f) << outcome.Name;
    }
}

TEST(FpsFloorOpening, TheEndlessDropIsFallenThroughNoFasterThanTheSpeedLimit)
{
    Approach drop = WalkInAndLand("endless", { 203.0f, 0.95f, 0.0f }, { .Right = true });
    drop.RestFrames = 2400;
    const std::vector<Outcome> outcomes = WalkApproaches(kWorld, { drop });
    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_GT(outcomes[0].Crossings, 20u);
    EXPECT_NEAR(outcomes[0].End.X, 206.0f, 1.1f) << "still between the floor and the ceiling over it";
    EXPECT_NEAR(outcomes[0].Velocity.Y, -50.0f, 1.0f);
}

TEST(FpsFloorOpening, TheOneWayOpeningIsWalkedAcross)
{
    const std::vector<Outcome> outcomes = WalkApproaches(
        kWorld, { Approach{ .Name = "one way", .Start = { -4.0f, 0.95f, 5.5f }, .Input = { .Forward = true } } });
    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_FALSE(outcomes[0].Crossed);
    EXPECT_NEAR(outcomes[0].End.Y, kStanding, 0.05f);
    EXPECT_LT(outcomes[0].End.Z, 1.0f) << "past the far side of the opening";
}
#endif
