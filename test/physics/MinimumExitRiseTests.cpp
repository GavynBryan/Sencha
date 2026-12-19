// How far a character is sure to rise out of an aperture lying in a floor
// (docs/zone/links.md, "Crossing upright").

#include "LinkCrossingHost.h"

#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <math/MinimumRise.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MovementTuning.h>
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
    constexpr float kStanding = 0.9f;
    constexpr float kHalfWidth = 1.0f;
    constexpr float kHalfHeight = 1.5f;
    constexpr float kDefaultRise = WorldLink{}.MinimumExitRise;

    const Quatf kOutOfAFloor = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
    const Quatf kOutOfACeiling = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f));
    const Quatf kOutOfAWall = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f));

    // A player's walk: quick to start and to stop on the ground, nothing slowing it in the air.
    struct Walk
    {
        float Stick = 1.0f;
        float GravityScale = 1.0f;

        ResolvedMovementTuning Tuning(bool onGround) const
        {
            ResolvedMovementTuning tuning;
            tuning.MaxSpeed = 4.5f;
            tuning.Acceleration = 10.0f;
            tuning.Friction = onGround ? 6.0f : 0.0f;
            tuning.GravityScale = GravityScale;
            return tuning;
        }
    };

    struct MotionTrace
    {
        std::vector<Vec3d> Centres;
        std::vector<Vec3d> Velocities;

        friend bool operator==(const MotionTrace&, const MotionTrace&) = default;
    };

    // Two apertures of one size, the room's at the origin and the hall's at (40, y, 0), and a floor under each.
    struct LinkedOpenings : LinkCrossingHost
    {
        LinkedOpenings(const Quatf& room, const Quatf& hall, float hallHeight, float rise)
        {
            (void)AddStaticBox(Physics, Vec3d(12.0f, 0.25f, 12.0f), Vec3d(0.0f, -0.25f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(12.0f, 0.25f, 12.0f), Vec3d(40.0f, -0.25f, 0.0f));
            const Vec2d mouth{ kHalfWidth, kHalfHeight };
            Import(kRoom, ApertureFacing(kRoomAperture, Vec3d::Zero(), room, mouth));
            Import(kHall, ApertureFacing(kHallAperture, Vec3d{ 40.0f, hallHeight, 0.0f }, hall, mouth));
            WorldLink link = LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture);
            link.MinimumExitRise = rise;
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link));
            ImportLinks(links);
        }

        // Looking along +X, at the hall's wall.
        EntityId Walker(const Vec3d& centre, const Vec3d& velocity = Vec3d::Zero())
        {
            World& world = Runtime.Entities();
            const EntityId walker = Character(centre, PersistentStoragePartition);
            world.AddComponent<LookOrientation>(walker, LookOrientation{ .Yaw = ToRadians(-90.0f) });
            world.TryGet<KinematicState>(walker)->Velocity = velocity;
            return walker;
        }

        const World& Reader() { return Runtime.Entities(); }
        bool Stands(EntityId walker) { return Reader().TryGet<SupportState>(walker)->Kind == SupportKind::Stable; }
        Vec3d VelocityOf(EntityId walker) { return Reader().TryGet<KinematicState>(walker)->Velocity; }
        std::uint32_t Crossings(EntityId walker) { return RelocationSerialOf(Reader(), walker); }

        // What a player holding forward asks of the next tick.
        MovementIntent HoldForward(EntityId walker, const Walk& walk)
        {
            *Runtime.Entities().TryGet<ResolvedMovementTuning>(walker) = walk.Tuning(Stands(walker));
            const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), LookOf(Reader(), walker).Yaw);
            return { .WishDir = facing.RotateVector(Vec3d::Forward()) * walk.Stick };
        }

        void Step(EntityId walker, const Walk& walk)
        {
            const MovementIntent intent = HoldForward(walker, walk);
            Movers.Reconcile(Runtime.Entities(), Partitions);
            (void)Sets.BuildPending();
            StepCharacterTick(Runtime.Entities(), &Movers, walker, intent, TickIndex++, kDt);
            Traversal.Drain();
        }

        MotionTrace Record(EntityId walker, const Walk& walk, int ticks)
        {
            MotionTrace trace;
            for (int tick = 0; tick < ticks; ++tick)
            {
                Step(walker, walk);
                trace.Centres.push_back(Centre(walker));
                trace.Velocities.push_back(VelocityOf(walker));
            }
            return trace;
        }

        std::uint64_t TickIndex = 0;
    };

    // The hall's opening stands in a wall and the room's lies in its floor.
    struct WallToFloor : LinkedOpenings
    {
        explicit WallToFloor(float rise = kDefaultRise)
            : LinkedOpenings(kOutOfAFloor, kOutOfAWall, kHalfHeight, rise)
        {
            (void)AddStaticBox(Physics, Vec3d(0.1f, 8.0f, 8.0f), Vec3d(40.1f, 4.0f, 0.0f));
        }

        EntityId WalkerAtTheWall(float away) { return Walker(Vec3d{ 40.0f - away, kStanding + 0.02f, 0.1f }); }

        // Forward held from `away` metres until it stands in the room, has gone back, or time is up.
        void WalkIn(EntityId walker, const Walk& walk)
        {
            const auto arrived = [&] { return Crossings(walker) == 2 || (Crossings(walker) == 1 && Stands(walker)); };
            for (int tick = 0; tick < 400 && !arrived(); ++tick)
                Step(walker, walk);
        }
    };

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
            const MovementIntent intent = stepped.HoldForward(replayed, walk);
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
