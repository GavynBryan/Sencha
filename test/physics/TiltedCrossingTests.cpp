// A floor's opening that lets out of a wall: the capsule stands up as it comes out,
// so what is beside the exit may be in its way (docs/zone/links.md, "Crossing upright").

#include "LinkCrossingHost.h"

#include <movement/CharacterRoom.h>
#include <movement/LinkCrossingLog.h>
#include <movement/MovementIntent.h>
#include <movement/components/CharacterFacts.h>
#include <world/relocation/RelocationSerial.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

using namespace LinkCrossingTest;

namespace
{
    constexpr float kHalfHeight = 0.9f;
    constexpr float kExitHeight = 3.0f;
    constexpr float kWallX = 40.0f;
    constexpr float kFall = 10.0f;

    // The room's opening lies in its floor at the origin, its upper edge towards +Z. The hall's
    // is in a wall at x = 40, facing -X, from a metre below ExitHeight to a metre above.
    struct DropWorld : LinkCrossingHost
    {
        explicit DropWorld(float exitRoll = 0.0f)
        {
            (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(0.0f, -0.25f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(0.1f, 8.0f, 8.0f), Vec3d(kWallX + 0.1f, kExitHeight, 0.0f));
            const Vec2d mouth{ 1.0f, 1.0f };
            Import(kRoom, ApertureFacing(kRoomAperture, Vec3d::Zero(),
                                         Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f)), mouth));
            Import(kHall, ApertureFacing(kHallAperture, Vec3d{ kWallX, kExitHeight, 0.0f },
                                         Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f))
                                             * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(exitRoll)),
                                         mouth));
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(),
                                                      LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture)));
            ImportLinks(links);
            Movers.RecordSweeps(true);
        }

        // A slab across the hall with its top, or its underside, at `height`.
        void AddHallFloor(float height) { AddHallSlab(height - 0.25f); }
        void AddHallCeiling(float height) { AddHallSlab(height + 0.25f); }
        void AddHallSlab(float centre)
        {
            (void)AddStaticBox(Physics, Vec3d(5.0f, 0.25f, 8.0f), Vec3d(kWallX - 5.0f, centre, 0.0f));
        }

        Vec3d CarriedThrough(const Vec3d& velocity)
        {
            return Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor)->AToB.Rotation.RotateVector(velocity);
        }

        EntityId Above(float x, float z) { return Character(Vec3d{ x, 2.0f, z }, PersistentStoragePartition); }

        bool DropThrough(EntityId character)
        {
            for (int tick = 0; tick < 30 && !Crossed(character); ++tick)
                Tick(character, Vec3d(0.0f, -kFall, 0.0f));
            return Crossed(character);
        }

        bool Crossed(EntityId character) { return RelocationSerialOf(Runtime.Entities(), character) == 1u; }

        bool HasRoomInTheWholeWorld(EntityId character)
        {
            return CharacterHasRoomAt(Physics, character, CharacterController{}, Vec3d::Up(), Centre(character), {});
        }

        LinkTraversalStats& Stats() { return EnsureLinkCrossings(Runtime.Entities()).Stats; }
    };

    struct Beside
    {
        const char* Name;
        float X;
        float Z;
    };
}

// A quarter turn of the exit's frame puts its other two edges above and below the capsule.
TEST(TiltedCrossing, TheCapsuleStandsUpClearOfTheRimWhicheverSideItComesOutAgainst)
{
    for (const float roll : { 0.0f, 90.0f })
        for (const Beside& at :
             { Beside{ "the lower edge", 0.0f, -0.65f }, Beside{ "the upper edge", 0.0f, 0.65f },
               Beside{ "the right edge", 0.65f, 0.0f }, Beside{ "the left edge", -0.65f, 0.0f },
               Beside{ "a corner", 0.65f, -0.65f } })
        {
            const std::string what = std::format("{}, the exit rolled {} degrees", at.Name, roll);
            DropWorld fx(roll);
            const EntityId faller = fx.Above(at.X, at.Z);
            ASSERT_TRUE(fx.DropThrough(faller)) << what;
            const Vec3d arrival = fx.Centre(faller);
            const Vec3d through =
                fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor)->AToB.TransformPoint({ at.X, 0, at.Z });
            EXPECT_NEAR(arrival.Y, through.Y, 1e-3f) << what << ": moved only along the exit's normal";
            EXPECT_NEAR(arrival.Z, through.Z, 1e-3f) << what << ": moved only along the exit's normal";
            EXPECT_LT(kWallX - arrival.X, kHalfHeight + kFall * kDt) << what;
            const bool againstTheCapsulesEnds = std::abs(arrival.Y - kExitHeight) > 0.5f;
            EXPECT_TRUE(!againstTheCapsulesEnds || fx.HasRoomInTheWholeWorld(faller))
                << what << ": legs or head left in the wall";

            const Vec3d out = fx.CarriedThrough(Vec3d(0.0f, -kFall, 0.0f));
            for (int tick = 0; tick < 12; ++tick)
                fx.Tick(faller, out);
            EXPECT_NEAR(arrival.X - fx.Centre(faller).X, kFall * kDt * 12.0f, 0.02f) << what << ": caught on the rim";
            EXPECT_EQ(fx.Stats().PutOnRim, 0u) << what;
        }
}

TEST(TiltedCrossing, WithRoomInTheOpeningItIsNotMoved)
{
    DropWorld fx;
    const EntityId faller = fx.Above(0.0f, 0.0f);
    ASSERT_TRUE(fx.DropThrough(faller));
    // At most the rest of the tick it crossed in.
    EXPECT_LT(kWallX - fx.Centre(faller).X, kFall * kDt + 0.01f);
    EXPECT_NEAR(fx.Centre(faller).Y, kExitHeight, 1e-3f);
}

TEST(TiltedCrossing, AFloorOrACeilingAtTheExitMovesItUpOrDownByWhatItNeeds)
{
    for (const bool floor : { true, false })
    {
        DropWorld fx;
        const float side = floor ? -1.0f : 1.0f;
        const float slab = kExitHeight + side;
        floor ? fx.AddHallFloor(slab) : fx.AddHallCeiling(slab);
        const EntityId faller = fx.Above(0.0f, side * 0.6f);
        ASSERT_TRUE(fx.DropThrough(faller)) << floor;
        EXPECT_NEAR(fx.Centre(faller).Y, slab - side * kHalfHeight, 0.05f) << floor;
        EXPECT_TRUE(fx.HasRoomInTheWholeWorld(faller) || kWallX - fx.Centre(faller).X < 0.3f) << floor;
    }
}

TEST(TiltedCrossing, WithNoRoomToStandUpTheCrossingIsRefusedAndItIsPutOnTheRim)
{
    for (const bool low : { true, false })
    {
        DropWorld fx;
        if (low)
        {
            // Half a metre short of the capsule's height.
            fx.AddHallFloor(kExitHeight - 0.65f);
            fx.AddHallCeiling(kExitHeight + 0.65f);
        }
        else
        {
            (void)AddMovingBox(fx.Physics, Vec3d(0.1f, 2.0f, 2.0f), Vec3d(kWallX - 0.3f, kExitHeight, 0.0f));
        }
        const EntityId faller = fx.Above(0.2f, 0.0f);
        EXPECT_FALSE(fx.DropThrough(faller)) << low;
        EXPECT_GT(fx.Stats().Refusals[static_cast<std::size_t>(CrossingRefusal::ExitBlocked)], 0u) << low;
        EXPECT_EQ(fx.Stats().PutOnRim, 1u) << low;
        EXPECT_NEAR(fx.Centre(faller).Y, kHalfHeight, 0.03f) << low;
        EXPECT_GT(std::max(std::abs(fx.Centre(faller).X), std::abs(fx.Centre(faller).Z)), 1.0f) << low;
    }
}

namespace
{
    constexpr float kRoomCeiling = 4.0f;
    constexpr float kWalk = 4.0f;

    // A walk into the hall's wall comes out of the room's floor, or of its ceiling four metres up, with
    // a slab `gap` metres from the opening on the side the character comes out to.
    struct RiseWorld : LinkCrossingHost
    {
        RiseWorld(bool outOfCeiling, float gap)
            : OutOfCeiling(outOfCeiling)
        {
            (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(0.0f, -0.25f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(0.0f, kRoomCeiling + 0.25f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(0.1f, 8.0f, 8.0f), Vec3d(kWallX + 0.1f, kExitHeight, 0.0f));
            const float slab = outOfCeiling ? kRoomCeiling - gap - 0.25f : gap + 0.25f;
            (void)AddStaticBox(Physics, Vec3d(2.0f, 0.25f, 2.0f), Vec3d(0.0f, slab, 0.0f));
            const Vec2d mouth{ 1.0f, 1.0f };
            Import(kRoom, ApertureFacing(kRoomAperture, Vec3d{ 0.0f, outOfCeiling ? kRoomCeiling : 0.0f, 0.0f },
                                         Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(outOfCeiling ? -90.0f : 90.0f)),
                                         mouth));
            Import(kHall, ApertureFacing(kHallAperture, Vec3d{ kWallX, kExitHeight, 0.0f },
                                         Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)), mouth));
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(),
                                                      LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture)));
            ImportLinks(links);
            Movers.RecordSweeps(true);
        }

        bool WalkIn(EntityId character)
        {
            for (int tick = 0; tick < 10 && RelocationSerialOf(Runtime.Entities(), character) == 0u; ++tick)
                Tick(character, Vec3d(kWalk, 0.0f, 0.0f));
            return RelocationSerialOf(Runtime.Entities(), character) == 1u;
        }

        float InFrontOfTheExit(EntityId character) { return OutOfCeiling ? kRoomCeiling - Centre(character).Y : Centre(character).Y; }

        LinkTraversalStats& Stats() { return EnsureLinkCrossings(Runtime.Entities()).Stats; }

        bool OutOfCeiling;
    };
}

TEST(TiltedCrossing, WithASlabCloseInFrontOfTheExitTheCharacterIsNeverLeftBehindItsPlane)
{
    for (const bool outOfCeiling : { false, true })
        for (const float gap : { 0.5f, 0.8f, 1.0f, 1.4f, 1.8f, 2.2f })
        {
            const std::string what = std::format("out of a {}, a slab {} m from the opening",
                                                 outOfCeiling ? "ceiling" : "floor", gap);
            RiseWorld fx(outOfCeiling, gap);
            const EntityId walker = fx.Character(Vec3d{ kWallX - 0.2f, kExitHeight, 0.0f }, PersistentStoragePartition);
            const bool crossed = fx.WalkIn(walker);
            EXPECT_EQ(crossed, gap > 0.9f) << what;
            if (crossed)
                EXPECT_GE(fx.InFrontOfTheExit(walker), ApertureTolerance::ExitSeparation - ApertureTolerance::PlaneSide)
                    << what << ": the centre is in the opening";
            else
                EXPECT_GT(fx.Stats().Refusals[static_cast<std::size_t>(CrossingRefusal::ExitBlocked)], 0u) << what;
        }
}

TEST(TiltedCrossing, TheBulkPassAndTheSharedStepDropThroughOnTheSameTickAtTheSamePlace)
{
    for (const float across : { 0.0f, 0.75f })
    {
        DropWorld stepped;
        DropWorld bulk;
        stepped.Movers.RecordSweeps(false);
        const EntityId replayed = stepped.Above(across, -0.6f);
        const EntityId live = bulk.Above(across, -0.6f);
        for (std::uint64_t tick = 0; tick < 120; ++tick)
        {
            StepBothWays(stepped, replayed, bulk, live, MovementIntent{}, tick);
            ASSERT_LT((stepped.Centre(replayed) - bulk.Centre(live)).Magnitude(), 1e-4f) << "tick " << tick;
            ASSERT_EQ(stepped.Crossed(replayed), bulk.Crossed(live)) << "tick " << tick;
        }
        EXPECT_TRUE(stepped.Crossed(replayed));
    }
}
