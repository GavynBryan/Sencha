// How far a character is sure to rise out of an aperture lying in a floor
// (docs/zone/links.md, "Crossing upright").

#include "LinkedOpenings.h"

#include <math/MinimumRise.h>
#include <movement/components/CharacterFacts.h>
#include <physics/components/CharacterController.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <span>
#include <string>
#include <vector>

using namespace LinkCrossingTest;

namespace
{
    // None lifts a character by its own speed as far as the rim: 0.26, 0.5 and 0.12 m.
    constexpr Walk kSlowWalks[] = { { .Stick = 0.5f, .GravityScale = 1.0f },
                                    { .Stick = 1.0f, .GravityScale = 2.07f },
                                    { .Stick = 0.5f, .GravityScale = 2.07f } };

    std::string Described(const Walk& walk, float away)
    {
        return std::format("stick {}, gravity scale {}, from {} m", walk.Stick, walk.GravityScale, away);
    }

    // Far enough apart that the crossings fall differently within a tick.
    constexpr float kAway[] = { 0.5f, 0.7f, 1.0f, 1.33f, 2.0f };

    // A quarter of a second, half a metre at the slowest of these walks.
    constexpr int kTicksToLeaveTheEdge = 15;
}

// The default, and the least the link asks of its author: half the height and the allowance.
TEST(MinimumExitRise, WalkingSlowlyIntoAWallThatOpensInAFloorEndsStandingOnTheRim)
{
    for (const float rise : { kDefaultRise, RiseToReachRim(CharacterController{}.Height) })
        for (const Walk& walk : kSlowWalks)
            for (const float away : kAway)
            {
                WallToFloor fx(rise);
                const EntityId walker = fx.WalkerAtTheWall(away);
                fx.WalkIn(walker, walk);
                // It may first find its feet on the opening's edge, so it must also walk on from there.
                (void)fx.Record(walker, walk, kTicksToLeaveTheEdge);
                const Vec3d centre = fx.Centre(walker);
                EXPECT_EQ(fx.Crossings(walker), 1u) << Described(walk, away) << ", rise " << rise;
                EXPECT_TRUE(fx.Stands(walker)) << Described(walk, away) << ", rise " << rise;
                EXPECT_NEAR(centre.Y, kStanding, 0.05f) << Described(walk, away) << ", rise " << rise;
                EXPECT_TRUE(std::abs(centre.X) > kHalfWidth || std::abs(centre.Z) > kHalfHeight)
                    << Described(walk, away) << ", rise " << rise << ": on the floor, not over the opening";
            }
}

TEST(MinimumExitRise, WithNoneItSinksBackIn)
{
    for (const Walk& walk : kSlowWalks)
        for (const float away : kAway)
        {
            WallToFloor fx(0.0f);
            const EntityId walker = fx.WalkerAtTheWall(away);
            fx.WalkIn(walker, walk);
            EXPECT_EQ(fx.Crossings(walker), 2u) << Described(walk, away);
        }
}

// Rises of 2.5 and 1.2 m at these scales, both above the least a link gives.
TEST(MinimumExitRise, AFastArrivalMovesExactlyAsWithNone)
{
    for (const float gravityScale : { 1.0f, 2.07f })
    {
        const Walk walk{ .Stick = 0.0f, .GravityScale = gravityScale };
        const auto flight = [&](float rise) {
            WallToFloor fx(rise);
            const EntityId walker = fx.Walker(Vec3d{ 39.0f, kHalfHeight, 0.1f }, Vec3d{ 7.0f, 1.0f, 0.5f });
            const MotionTrace trace = fx.Record(walker, walk, 30);
            EXPECT_EQ(fx.Crossings(walker), 1u);
            return trace;
        };
        EXPECT_TRUE(flight(kDefaultRise) == flight(0.0f)) << "gravity scale " << gravityScale;
    }
}

TEST(MinimumExitRise, OutOfAWallOrACeilingChangesNothing)
{
    struct Exit
    {
        const char* Name;
        Quatf Facing;
        float Height;
    };
    for (const Exit& exit : { Exit{ "wall", kOutOfAWall, 3.0f }, Exit{ "ceiling", kOutOfACeiling, 4.0f } })
    {
        const auto fall = [&](float rise) {
            LinkedOpenings fx(kOutOfAFloor, exit.Facing, exit.Height, rise);
            const EntityId walker = fx.Walker(Vec3d{ 0.0f, 1.2f, 0.0f });
            const MotionTrace trace = fx.Record(walker, { .Stick = 0.0f }, 90);
            EXPECT_EQ(fx.Crossings(walker), 1u) << exit.Name;
            return trace;
        };
        EXPECT_TRUE(fall(5.0f) == fall(0.0f)) << exit.Name;
    }
}

TEST(MinimumExitRise, AFallBetweenTwoFloorsSettlesAtOneHeight)
{
    struct Fall
    {
        float From;
        float Rise;
    };
    std::vector<Fall> falls;
    for (const float from : { 0.3f, 0.8f, 1.2f, 2.3f, 4.0f })
        for (const float rise : { 0.0f, kDefaultRise })
            falls.push_back({ from, rise });
    for (const Fall& fall : falls)
    {
        LinkedOpenings fx(kOutOfAFloor, kOutOfAFloor, 0.0f, fall.Rise);
        const EntityId faller = fx.Walker(Vec3d{ 0.0f, fall.From, 0.0f });
        std::vector<float> peaks;
        for (std::uint32_t pass = 1; pass <= 400; ++pass)
        {
            float peak = 0.0f;
            while (fx.Crossings(faller) < pass)
                fx.Step(faller, { .Stick = 0.0f });
            while (fx.Crossings(faller) == pass && fx.VelocityOf(faller).Y > 0.0f)
            {
                fx.Step(faller, { .Stick = 0.0f });
                peak = std::max(peak, fx.Centre(faller).Y);
            }
            peaks.push_back(peak);
        }
        // What one tick's fall at the plane is worth in height, which is all the tick grid can move a peak by.
        const float highest = std::max(fall.From, fall.Rise);
        const float withinATick = std::sqrt(2.0f * WorldGravity{}.Strength * highest) * kDt;
        for (const float peak : peaks)
            EXPECT_NEAR(peak, highest, withinATick) << "from " << fall.From << ", rise " << fall.Rise;
        const auto [least, most] = std::ranges::minmax(std::span(peaks).last(200));
        const auto [leastBefore, mostBefore] = std::ranges::minmax(std::span(peaks).subspan(100, 100));
        EXPECT_NEAR(least, leastBefore, 1e-3f) << "from " << fall.From << ", rise " << fall.Rise;
        EXPECT_NEAR(most, mostBefore, 1e-3f) << "from " << fall.From << ", rise " << fall.Rise;
    }
}

TEST(MinimumExitRise, TheBulkPassAndTheSharedStepRaiseItOnTheSameTickAlike)
{
    for (const Walk& walk : kSlowWalks)
    {
        WallToFloor stepped;
        WallToFloor bulk;
        bulk.Movers.RecordSweeps(true);
        const EntityId replayed = stepped.WalkerAtTheWall(1.0f);
        const EntityId live = bulk.WalkerAtTheWall(1.0f);
        for (std::uint64_t tick = 0; tick < 150; ++tick)
        {
            const MovementIntent intent = stepped.HoldStick(replayed, walk);
            StepBothWays(stepped, replayed, bulk, live, intent, tick);
            ASSERT_EQ(stepped.Crossings(replayed), bulk.Crossings(live)) << Described(walk, 1.0f) << ", tick " << tick;
            ASSERT_EQ(stepped.VelocityOf(replayed), bulk.VelocityOf(live))
                << Described(walk, 1.0f) << ", tick " << tick;
            ASSERT_LT((stepped.Centre(replayed) - bulk.Centre(live)).Magnitude(), 1e-4f)
                << Described(walk, 1.0f) << ", tick " << tick;
        }
        EXPECT_EQ(stepped.Crossings(replayed), 1u);
    }
}
