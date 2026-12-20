#include "FpsApproachWalk.h"

#include <math/Angle.h>

#include <gtest/gtest.h>

#include <format>
#include <string>
#include <utility>
#include <vector>

// docs/zone/links.md, "Crossing upright", through the template's real module and input path.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsMomentum, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    constexpr const char* kWorld = "momentum";
    constexpr float kStanding = 0.92f;
    constexpr float kLedgeTop = 2.0f;
    constexpr float kFarLedgeStart = 113.0f;
    constexpr float kGapFloor = -3.0f;
    constexpr float kDeck = 14.0f;

    // Holds `input` until it crosses and `after` from then on, long enough to land.
    Approach CrossAndLand(std::string name, const Vec3d& start, const Hands& input, const Hands& after = {})
    {
        return Approach{
            .Name = std::move(name), .Start = start, .Input = input, .LeaveTicks = 0, .Return = after
        };
    }

    std::string Where(const Outcome& outcome)
    {
        return std::format("{}: crossed {} times, arrived ({:.2f}, {:.2f}, {:.2f}), ended ({:.2f}, {:.2f}, {:.2f})",
                           outcome.Name, outcome.Crossings, outcome.Arrival.X, outcome.Arrival.Y, outcome.Arrival.Z,
                           outcome.End.X, outcome.End.Y, outcome.End.Z);
    }
}

TEST(FpsMomentum, ADropDownTheShaftFliesOutOfTheWallOntoTheFarLedge)
{
    const Hands forward{ .Forward = true };
    for (const Outcome& outcome : WalkApproaches(
             kWorld, { CrossAndLand("no key held", { 0.0f, 14.9f, 0.0f }, {}),
                       CrossAndLand("walked in, then let go", { 0.0f, 14.95f, 3.0f }, forward),
                       CrossAndLand("forward held all the way", { 0.0f, 14.95f, 3.0f }, forward, forward),
                       CrossAndLand("from the west side", { -3.0f, 14.95f, 0.0f }, { .Right = true }),
                       CrossAndLand("from the north side, then let go", { 0.0f, 14.95f, -2.2f }, { .Back = true }) }))
    {
        EXPECT_EQ(outcome.Crossings, 1u) << Where(outcome);
        EXPECT_GT(outcome.End.X, kFarLedgeStart) << Where(outcome);
        EXPECT_NEAR(outcome.End.Y, kLedgeTop + kStanding, 0.05f) << Where(outcome);
    }
}

TEST(FpsMomentum, WithoutTheDropTheGapIsNotCrossed)
{
    const Hands forward{ .Forward = true };
    std::vector<Approach> approaches{
        CrossAndLand("stepped into the opening", { 0.0f, 0.95f, 3.5f }, forward),
        CrossAndLand("stepped in, forward held", { 0.0f, 0.95f, 3.5f }, forward, forward),
        CrossAndLand("jumped into the opening", { 0.0f, 0.95f, 3.5f }, forward, forward),
    };
    approaches.back().JumpFrom = 15;
    approaches.back().JumpTo = 16;
    for (const int jumpAt : { 50, 55, 58, 60, 63 })
    {
        Approach run = CrossAndLand(std::format("ran and jumped at tick {}", jumpAt), { 100.5f, 2.95f, 0.0f },
                                    { .Right = true });
        run.JumpFrom = jumpAt;
        run.JumpTo = jumpAt + 1;
        approaches.push_back(run);
    }
    for (const Outcome& outcome : WalkApproaches(kWorld, std::move(approaches)))
    {
        EXPECT_LT(outcome.End.X, kFarLedgeStart) << Where(outcome);
        EXPECT_LT(outcome.End.Y, kLedgeTop + 0.5f) << Where(outcome) << ": still over the gap or standing";
    }
}

// Stages are timed in ticks, so walks end as at 240 frames a second; held longer, the first would cross twice.
TEST(FpsMomentum, WalksEndAsAtTwoHundredFortyFramesASecondAtSixty)
{
    const Hands forward{ .Forward = true };
    Approach jumped = CrossAndLand("jumped into the opening", { 0.0f, 0.95f, 3.5f }, forward, forward);
    jumped.JumpFrom = 15;
    jumped.JumpTo = 16;
    const std::vector<Outcome> outcomes = WalkApproaches(
        kWorld, { CrossAndLand("forward held all the way", { 0.0f, 14.95f, 3.0f }, forward, forward), jumped }, 60.0);
    ASSERT_EQ(outcomes.size(), 2u);
    EXPECT_EQ(outcomes[0].Crossings, 1u) << Where(outcomes[0]);
    EXPECT_GT(outcomes[0].End.X, kFarLedgeStart) << Where(outcomes[0]);
    EXPECT_NEAR(outcomes[0].End.Y, kLedgeTop + kStanding, 0.05f) << Where(outcomes[0]);
    EXPECT_LT(outcomes[1].End.X, kFarLedgeStart) << Where(outcomes[1]);
}

TEST(FpsMomentum, EveryPlaceItLandsLeadsBackToTheDeck)
{
    const std::vector<Outcome> outcomes = WalkApproaches(
        kWorld, { CrossAndLand("gap to low room", { 109.0f, kGapFloor + 0.95f, -1.0f }, { .Forward = true }),
                  CrossAndLand("far ledge to deck", { 129.0f, kLedgeTop + 0.95f, 0.0f }, { .Right = true }),
                  CrossAndLand("low room to deck", { 4.0f, 0.95f, -5.0f }, { .Forward = true }) });
    ASSERT_EQ(outcomes.size(), 3u);
    for (const Outcome& outcome : outcomes)
        EXPECT_EQ(outcome.Crossings, 1u) << Where(outcome);
    EXPECT_NEAR(outcomes[0].End.Y, kStanding, 0.05f) << Where(outcomes[0]);
    EXPECT_LT(outcomes[0].End.X, 7.0f) << Where(outcomes[0]);
    for (const Outcome& outcome : { outcomes[1], outcomes[2] })
        EXPECT_NEAR(outcome.End.Y, kDeck + kStanding, 0.05f) << Where(outcome);
}

TEST(FpsMomentum, WalkedIntoTheWallThatOpensInTheFloorItStepsOffOntoTheEdge)
{
    const Hands back{ .Back = true };
    const std::vector<Outcome> outcomes =
        WalkApproaches(kWorld, { CrossAndLand("into the wall", { 0.0f, 0.95f, 5.0f }, back, back) });
    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_EQ(outcomes[0].Crossings, 1u) << Where(outcomes[0]);
    EXPECT_NEAR(outcomes[0].End.X, 4.0f, 0.1f) << Where(outcomes[0]);
    EXPECT_NEAR(outcomes[0].End.Y, kStanding, 0.05f) << Where(outcomes[0]);
}

TEST(FpsMomentum, BackedIntoTheWallThatOpensInTheFloorItStepsOffWhereverItLooks)
{
    const Hands back{ .Back = true };
    std::vector<Approach> approaches;
    for (const float pitch : { -60.0f, -20.0f, 20.0f })
        for (const float side : { -15.0f, 0.0f, 15.0f })
        {
            Approach approach = CrossAndLand(std::format("looking {}, {} to a side", pitch, side),
                                             { 0.0f, 0.95f, 5.0f }, back, back);
            approach.Look = { ToRadians(side), ToRadians(pitch) };
            approaches.push_back(approach);
        }
    for (const Outcome& outcome : WalkApproaches(kWorld, std::move(approaches)))
    {
        EXPECT_EQ(outcome.Crossings, 1u) << Where(outcome);
        EXPECT_NEAR(outcome.End.Y, kStanding, 0.05f) << Where(outcome);
    }
}

// Walking straight in leaves it no speed across the opening, so with the key let go it falls back through.
TEST(FpsMomentum, WalkedIntoTheWallThatOpensInTheFloorAndLetGoItComesBackOutOfTheWall)
{
    const std::vector<Outcome> outcomes =
        WalkApproaches(kWorld, { CrossAndLand("into the wall", { 0.0f, 0.95f, 5.0f }, { .Back = true }) });
    ASSERT_EQ(outcomes.size(), 1u);
    EXPECT_EQ(outcomes[0].Crossings, 2u) << Where(outcomes[0]);
    EXPECT_NEAR(outcomes[0].Arrival.X, 4.0f, 0.1f) << Where(outcomes[0]);
    EXPECT_NEAR(outcomes[0].End.Y, kStanding, 0.05f) << Where(outcomes[0]);
}
#endif
