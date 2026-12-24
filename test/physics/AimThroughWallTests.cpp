// A character walked or backed into a wall whose other end lies in a floor or a ceiling
// (docs/gameplay/relocation.md, "Aim"): its aim, its body and its held stick agree.

#include "LinkedOpenings.h"
#include "../support/AimThroughLink.h"
#include "../support/AngleBetween.h"
#include "../support/TurnedUps.h"

#include <gtest/gtest.h>
#include <math/Angle.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/GravityFrame.h>

#include <cmath>
#include <format>
#include <optional>
#include <string>

using namespace LinkCrossingTest;
using namespace aim_through_link;

namespace
{
    struct Gait
    {
        const char* Name;
        // The look's heading when it goes straight at the hall's wall, in degrees.
        float Heading;
        Vec3d Held;
    };
    const Gait kGaits[] = { { "walking in", -90.0f, Vec3d::Forward() }, { "backing in", 90.0f, Vec3d::Backward() } };

    constexpr float kAwayFromTheWall = 0.7f;

    const LookOrientation& LookAt(LinkedOpenings& fx, EntityId walker)
    {
        return *fx.Reader().TryGet<LookOrientation>(walker);
    }

    EntityId WalkerLooking(LinkedOpenings& fx, const Vec3d& centre, const AimAngles& aim)
    {
        const EntityId walker = fx.Walker(centre);
        World& world = fx.Runtime.Entities();
        LookOrientation& look = *world.TryGet<LookOrientation>(walker);
        ApplyLook(look, aim.Yaw, aim.Pitch);
        world.TryGet<LocalTransform>(walker)->Value.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw);
        return walker;
    }

    // At the wall, `aim` to one side of the gait's heading, so that the stick walks it into the opening.
    EntityId WalkerAtTheOpening(LinkedOpenings& fx, const Gait& gait, const AimAngles& aim)
    {
        const float side = YawBetween(aim.Yaw, ToRadians(gait.Heading));
        return WalkerLooking(fx, fx.AtTheWall(kAwayFromTheWall, kAwayFromTheWall * std::tan(side)), aim);
    }

    void WalkUntilCrossed(LinkedOpenings& fx, EntityId walker, const Walk& walk)
    {
        for (int tick = 0; tick < 120 && fx.Crossings(walker) == 0; ++tick)
            fx.Step(walker, walk);
        EXPECT_EQ(fx.Crossings(walker), 1u);
    }

    // Walks until the tick it crosses in and checks what that tick left; the change of heading.
    float CrossAndCheck(LinkedOpenings& fx, EntityId walker, const Walk& walk, const AimAngles& aim)
    {
        WalkUntilCrossed(fx, walker, walk);
        const LookOrientation look = LookAt(fx, walker);
        const float change = YawBetween(look.Yaw, aim.Yaw);
        EXPECT_NEAR(look.Pitch, aim.Pitch, 1e-5f);

        const Quatf body = fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation;
        EXPECT_NEAR(YawBetween(YawOfRotation(body), look.Yaw), 0.0f, 1e-4f) << "the body faces along the aim";
        const Vec3d wished = fx.Reader().TryGet<MovementIntent>(walker)->WishDir;
        const Vec3d asked = fx.HoldStick(walker, walk).WishDir;
        EXPECT_LT((wished - asked).Magnitude(), 1e-4f) << "the key goes on asking for the way it asked";
        return change;
    }

    template <typename Fixture>
    void ExpectEveryAimThroughTurnsAlike()
    {
        std::optional<float> headingChange;
        for (const Gait& gait : kGaits)
            for (const AimAngles& aim : AimsAround({ gait.Heading }))
            {
                SCOPED_TRACE(std::format("{}, yaw {}, looking {}", gait.Name, ToDegrees(aim.Yaw), ToDegrees(aim.Pitch)));
                Fixture fx;
                const EntityId walker = WalkerAtTheOpening(fx, gait, aim);
                const float change = CrossAndCheck(fx, walker, { .Held = gait.Held }, aim);
                if (!headingChange)
                    headingChange = change;
                EXPECT_NEAR(YawBetween(change, *headingChange), 0.0f, 1e-4f);
            }
    }
}

TEST(AimThroughWall, IntoAWallThatOpensInAFloorEveryAimTurnsAlike)
{
    ExpectEveryAimThroughTurnsAlike<WallToFloor>();
}

TEST(AimThroughWall, IntoAWallThatOpensInACeilingEveryAimTurnsAlike)
{
    ExpectEveryAimThroughTurnsAlike<WallToCeiling>();
}

TEST(AimThroughWall, IntoAWallThatOpensInAFloorAHeldKeyWalksOffTheRim)
{
    for (const Gait& gait : kGaits)
        for (const AimAngles& aim : AimsAround({ gait.Heading }))
        {
            SCOPED_TRACE(std::format("{}, yaw {}, looking {}", gait.Name, ToDegrees(aim.Yaw), ToDegrees(aim.Pitch)));
            const Walk walk{ .Held = gait.Held };
            WallToFloor fx;
            const EntityId walker = WalkerAtTheOpening(fx, gait, aim);
            WalkUntilCrossed(fx, walker, walk);

            const Vec3d wished = fx.HoldStick(walker, walk).WishDir;
            Vec3d before = fx.Centre(walker);
            for (int tick = 0; tick < 200 && !fx.Stands(walker); ++tick)
            {
                fx.Step(walker, walk);
                ASSERT_EQ(fx.HoldStick(walker, walk).WishDir, wished) << "tick " << tick;
                const Vec3d centre = fx.Centre(walker);
                ASSERT_GT((centre - before).Dot(wished), -1e-3f) << "tick " << tick << ": went back on itself";
                before = centre;
            }
            EXPECT_EQ(fx.Crossings(walker), 1u) << "fell back in";
            EXPECT_TRUE(fx.Stands(walker));
            EXPECT_TRUE(std::abs(before.X) > kHalfWidth || std::abs(before.Z) > kHalfHeight);
        }
}

// A body with no look is read as one looking level along it, so a wall turns it as it turns everyone.
TEST(AimThroughWall, IntoAWallThatOpensInAFloorABodyWithNoLookTurnsAsOneWithALook)
{
    std::optional<float> headingChange;
    for (const float side : { -30.0f, 0.0f, 30.0f, 90.0f, 180.0f })
    {
        SCOPED_TRACE(side);
        const float yaw = ToRadians(-90.0f + side);
        WallToFloor fx;
        const EntityId walker = WalkerLooking(fx, fx.AtTheWall(0.7f, 0.0f), { yaw, 0.0f });
        fx.Runtime.Entities().RemoveComponent<LookOrientation>(walker);
        fx.Runtime.Entities().TryGet<KinematicState>(walker)->Velocity = Vec3d{ 6.0f, 0.0f, 0.0f };
        for (int tick = 0; tick < 60 && fx.Crossings(walker) == 0; ++tick)
            fx.Step(walker, { .Stick = 0.0f });
        ASSERT_EQ(fx.Crossings(walker), 1u);
        const float change =
            YawBetween(YawOfRotation(fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation), yaw);
        if (!headingChange)
            headingChange = change;
        EXPECT_NEAR(YawBetween(change, *headingChange), 0.0f, 1e-4f);
    }
}

namespace
{
    struct WalkedTick
    {
        std::uint32_t Crossings = 0;
        Vec3d Centre;
        Vec3d Wish;
        AimAngles Look;
        bool Stands = false;
    };

    // The stick held from `start`, over real floors and walls, in the walker's own axes.
    std::vector<WalkedTick> WalkedFrom(LinkedOpenings& fx, const Vec3d& start, const Walk& walk)
    {
        const EntityId walker = fx.Walker(start);
        std::vector<WalkedTick> ticks;
        for (int tick = 0; tick < 170; ++tick)
        {
            fx.Step(walker, walk);
            const LookOrientation& look = LookAt(fx, walker);
            ticks.push_back({ .Crossings = fx.Crossings(walker),
                              .Centre = WorldToFrame(fx.Frame, fx.Centre(walker)),
                              .Wish = fx.Reader().TryGet<MovementIntent>(walker)->WishDir,
                              .Look = { look.Yaw, look.Pitch },
                              .Stands = fx.Stands(walker) });
        }
        return ticks;
    }

    // Held into the hall's wall and on out of the room's floor.
    std::vector<WalkedTick> WalkedIntoTheWall(LinkedOpenings& fx)
    {
        return WalkedFrom(fx, LinkedOpenings::AtTheWall(1.5f, 0.1f), {});
    }

    // Dropped into the room's floor by the edge that is the hall opening's foot, so that it comes out of the wall
    // nearer the hall's floor than half its height and has to be moved to stand.
    std::vector<WalkedTick> DroppedOutByTheFloor(LinkedOpenings& fx)
    {
        return WalkedFrom(fx, Vec3d(1.1f, 2.0f, 0.0f), { .Stick = 0.0f });
    }

    // The backend's millimetre of tolerance decides whether a foot lands on one tick or the next, which is worth 2 cm.
    void ExpectTheSameWalk(const std::vector<WalkedTick>& wall, const std::vector<WalkedTick>& floor)
    {
        ASSERT_EQ(floor.back().Crossings, 1u);
        ASSERT_TRUE(floor.back().Stands);
        for (std::size_t tick = 0; tick < floor.size(); ++tick)
        {
            SCOPED_TRACE(tick);
            ASSERT_EQ(wall[tick].Crossings, floor[tick].Crossings);
            ASSERT_LT((wall[tick].Centre - floor[tick].Centre).Magnitude(), 0.03f);
            ASSERT_LT((wall[tick].Wish - floor[tick].Wish).Magnitude(), 1e-3f);
            ASSERT_NEAR(YawBetween(wall[tick].Look.Yaw, floor[tick].Look.Yaw), 0.0f, 1e-3f);
            ASSERT_NEAR(wall[tick].Look.Pitch, floor[tick].Look.Pitch, 1e-3f);
        }
        EXPECT_TRUE(wall.back().Stands);
    }

    // The room's opening lies in its floor, rolled so that to one who stands on the wall in front the hall's wall and it
    // are two doorways of an upright building.
    struct RolledFloorOpening : LinkedOpenings
    {
        explicit RolledFloorOpening(const Quatf& stands)
            : LinkedOpenings(TurnedByDegrees(0.0f, 0.0f, 90.0f) * TurnedByDegrees(0.0f, -90.0f, 0.0f), kOutOfAWall,
                             kHalfHeight, kDefaultRise, stands)
        {
            AddBox(Vec3d(0.1f, 8.0f, 8.0f), Vec3d(kHallX + 0.1f, 4.0f, 0.0f));
        }
    };
}

TEST(AimThroughWall, OneWhoStandsOnAWallWalksThroughAsOnTheFloorOfTheTurnedScene)
{
    WallToFloor upright;
    const std::vector<WalkedTick> floor = WalkedIntoTheWall(upright);
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        WallToFloor turned(kDefaultRise, *CanonicalGravityFrame(turn.Rotation));
        ASSERT_NO_FATAL_FAILURE(ExpectTheSameWalk(WalkedIntoTheWall(turned), floor));
    }
}

// The World sees no tilt in it, and the capsule still has to be stood up along the walker's own up.
TEST(AimThroughWall, AnOrdinaryDoorwayFindsRoomToStandForOneOnAWall)
{
    for (const auto& travel : { &WalkedIntoTheWall, &DroppedOutByTheFloor })
    {
        RolledFloorOpening upright(Quatf::Identity());
        RolledFloorOpening turned(*CanonicalGravityFrame(TurnedByDegrees(-90.0f, 0.0f, 0.0f)));
        const Quatf through = turned.Reader().TryGetResource<ResolvedLinks>()->Find(kDoor)->BToA.Rotation;
        ASSERT_TRUE(KeepsWorldUp(through));
        ASSERT_FALSE(KeepsUp(through, UpOf(turned.Frame)));
        const std::vector<WalkedTick> floor = travel(upright);
        ASSERT_NO_FATAL_FAILURE(ExpectTheSameWalk(travel(turned), floor));
    }
}
