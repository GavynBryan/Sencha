#include "CapturedLog.h"

#include <authored/VerbInvocation.h>
#include <controller/LookOrientation.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/components/CharacterFacts.h>
#include <pawn/PawnKit.h>
#include <pawn/PawnVerbs.h>
#include <pawn/PlayerStart.h>
#include <time/SimClock.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <numbers>

//=============================================================================
// Where players begin: an arrival point tagged arrival.start. With several,
// every machine takes the one with the lowest persistent id; with none, the
// default, and both are said out loud.
//=============================================================================
namespace
{
    struct StartWorld
    {
        StartWorld()
            : Schema([] {
                WorldComponentSchema schema;
                ComponentRegistrar components(&schema, nullptr, nullptr);
                RegisterEngineComponents(components);
                schema.Seal();
                return schema;
            }())
            , Runtime(Schema)
        {
            InstallPawnVocabulary(Entities());
            Log = &Logging.GetLogger<StartWorld>();
            Captured = &Logging.AddSink<CapturedLog>();
        }

        World& Entities() { return Runtime.Entities(); }

        EntityId Place(std::uint64_t id, Vec3d at, bool arrival, bool tagged,
                       StoragePartitionId partition = StoragePartitionId::Default(),
                       Quatf facing = Quatf::Identity())
        {
            World& world = Entities();
            const EntityId entity = world.CreateEntity(partition);
            const Transform3f pose{ at, facing, Vec3d::One() };
            world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            world.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ PersistentEntityId{ id } });
            if (arrival)
                world.AddComponent<ArrivalPoint>(entity);
            if (tagged)
            {
                GameplayTagContainer tags;
                (void)tags.GrantBaseline(world.GetResource<GameplayTagRegistry>().FindTag(kPlayerStartTag));
                world.AddComponent<GameplayTagContainer>(entity, tags);
            }
            return entity;
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
        FixedSimulationLoop Clock;
        LoggingProvider Logging;
        Logger* Log = nullptr;
        CapturedLog* Captured = nullptr;
    };
}

TEST(PlayerStart, ALevelWithATaggedStartSpawnsThere)
{
    StartWorld w;
    (void)w.Place(0x10, Vec3d(5.0f, 0.0f, 0.0f), true, false);  // a save station's arrival point
    (void)w.Place(0x11, Vec3d(-3.0f, 0.0f, 0.0f), false, true); // tagged, but not an arrival point
    (void)w.Place(0x20, Vec3d(1.0f, 1.0f, 6.0f), true, true);

    const ArrivalPointPlace start = PlayerStartPlace(w.Entities(), *w.Log);
    EXPECT_EQ(start.Place.Position, Vec3d(1.0f, 1.0f, 6.0f));
    EXPECT_TRUE(w.Captured->Warnings().empty());
}

TEST(PlayerStart, ALevelWithoutOneSpawnsAtTheDefaultAndSaysSo)
{
    StartWorld w;
    (void)w.Place(0x10, Vec3d(5.0f, 0.0f, 0.0f), true, false);

    const ArrivalPointPlace start = PlayerStartPlace(w.Entities(), *w.Log);
    EXPECT_EQ(start.Place.Position, kDefaultPlayerStart);
    EXPECT_EQ(start.Place.Rotation, Quatf::Identity());
    EXPECT_EQ(w.Captured->Count(LogLevel::Warning, "spawning at the default position"), 1u);
}

TEST(PlayerStart, SeveralStartsTakeTheLowestIdAndSaySo)
{
    StartWorld w;
    (void)w.Place(0x30, Vec3d(3.0f, 1.0f, 0.0f), true, true);
    const EntityId lowest = w.Place(0x07, Vec3d(7.0f, 1.0f, 0.0f), true, true);
    (void)w.Place(0x50, Vec3d(5.0f, 1.0f, 0.0f), true, true);

    const PlayerStarts starts = FindPlayerStarts(w.Entities());
    EXPECT_EQ(starts.Count, 3u);
    ASSERT_TRUE(starts.First.has_value());
    EXPECT_EQ(starts.First->Entity, lowest);
    EXPECT_EQ(PlayerStartPlace(w.Entities(), *w.Log).Place.Position, Vec3d(7.0f, 1.0f, 0.0f));
    EXPECT_EQ(w.Captured->Count(LogLevel::Warning, "3 arrival points are tagged arrival.start"), 1u);
}

TEST(PlayerStart, ReturnToStartPutsACharacterOnItsZonesStartAtRest)
{
    StartWorld w;
    World& world = w.Entities();
    constexpr StoragePartitionId kZone{ 4 };
    (void)w.Place(0x01, Vec3d(-9.0f, 1.0f, 0.0f), true, true);
    (void)w.Place(0x40, Vec3d(2.0f, 1.0f, 3.0f), true, true, kZone);
    const EntityId walker = w.Place(0x41, Vec3d(2.0f, -40.0f, 3.0f), false, false, kZone);
    world.AddComponent<KinematicState>(walker, KinematicState{});
    world.TryGet<KinematicState>(walker)->Velocity = Vec3d(0.0f, -20.0f, 0.0f);

    PawnOperations pawns(world, w.Clock);
    EXPECT_EQ(pawns.ReturnToStart({}, walker), VerbAdmission::Accepted);
    EXPECT_EQ(world.TryGet<LocalTransform>(walker)->Value.Position, Vec3d(2.0f, 1.0f, 3.0f))
        << "the start in the character's own zone, not the lower id elsewhere";
    EXPECT_EQ(world.TryGet<KinematicState>(walker)->Velocity, Vec3d::Zero());

    const EntityId elsewhere = w.Place(0x42, Vec3d(0.0f, -40.0f, 0.0f), false, false);
    EXPECT_EQ(pawns.ReturnToStart({}, elsewhere), VerbAdmission::Accepted);
    EXPECT_EQ(world.TryGet<LocalTransform>(elsewhere)->Value.Position, Vec3d(-9.0f, 1.0f, 0.0f))
        << "with no start in its own zone, wherever the level put one";
}

TEST(PlayerStart, ReturnToStartTurnsACharacterBackToTheStartsFacing)
{
    StartWorld w;
    World& world = w.Entities();
    constexpr float kQuarter = std::numbers::pi_v<float> / 2.0f;
    (void)w.Place(0x01, Vec3d(2.0f, 1.0f, 3.0f), true, true, StoragePartitionId::Default(),
                  Quatf::FromAxisAngle(Vec3d::Up(), kQuarter));

    // One whose rotation follows its aim, and one whose rotation is its own.
    const EntityId aimer = w.Place(0x41, Vec3d(0.0f, -40.0f, 0.0f), false, false, StoragePartitionId::Default(),
                                   Quatf::FromAxisAngle(Vec3d::Up(), 2.5f));
    world.AddComponent<LookOrientation>(aimer, LookOrientation{ .Yaw = 2.5f, .Pitch = 0.3f });
    world.AddComponent<AimFacing>(aimer);
    const EntityId walker = w.Place(0x42, Vec3d(0.0f, -40.0f, 0.0f), false, false, StoragePartitionId::Default(),
                                    Quatf::FromAxisAngle(Vec3d::Up(), -1.0f));

    PawnOperations pawns(world, w.Clock);
    ASSERT_EQ(pawns.ReturnToStart({}, aimer), VerbAdmission::Accepted);
    ASSERT_EQ(pawns.ReturnToStart({}, walker), VerbAdmission::Accepted);
    const LookOrientation& look = *world.TryGet<LookOrientation>(aimer);
    EXPECT_NEAR(look.Yaw, kQuarter, 1e-5f) << "the aim is what turns a body that faces it";
    EXPECT_FLOAT_EQ(look.Pitch, 0.3f) << "only the heading is the start's";
    EXPECT_NEAR(YawOfRotation(world.TryGet<LocalTransform>(aimer)->Value.Rotation), kQuarter, 1e-5f)
        << "the body turns with its aim at once, not at the next tick";
    EXPECT_NEAR(YawOfRotation(world.TryGet<LocalTransform>(walker)->Value.Rotation), kQuarter, 1e-5f);
}

TEST(PlayerStart, AStartTiltedByItsDesignerStillStandsAPlayerUpright)
{
    StartWorld w;
    constexpr float kQuarter = std::numbers::pi_v<float> / 2.0f;
    const Quatf tilted = Quatf::FromAxisAngle(Vec3d::Up(), kQuarter)
        * Quatf::FromAxisAngle(Vec3d::Right(), std::numbers::pi_v<float> / 6.0f);
    (void)w.Place(0x01, Vec3d(2.0f, 1.0f, 3.0f), true, true, StoragePartitionId::Default(), tilted);

    const EntityId walker = w.Place(0x41, Vec3d(0.0f, -40.0f, 0.0f), false, false);
    PawnOperations pawns(w.Entities(), w.Clock);
    ASSERT_EQ(pawns.ReturnToStart({}, walker), VerbAdmission::Accepted);
    const Quatf facing = w.Entities().TryGet<LocalTransform>(walker)->Value.Rotation;
    EXPECT_TRUE(KeepsWorldUp(facing));
    EXPECT_NEAR(YawOfRotation(facing), kQuarter, 1e-5f);
}

TEST(PlayerStart, AStartOnAWallFacesAPlayerItsOwnWayAboutItsOwnUp)
{
    StartWorld w;
    World& world = w.Entities();
    const GravityFrame onAWall{ *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f))) };
    constexpr float kFaces = 0.7f;
    const EntityId start = w.Place(0x20, Vec3d(1.0f, 1.0f, 6.0f), true, true, StoragePartitionId::Default(),
                                   StandingRotation(onAWall, kFaces));
    world.AddComponent<GravityFrame>(start, onAWall);
    const EntityId aimer = w.Place(0x41, Vec3d(2.0f, -40.0f, 3.0f), false, false);
    world.AddComponent<GravityFrame>(aimer, GravityFrame{});
    world.AddComponent<LookOrientation>(aimer, LookOrientation{ .Yaw = 2.5f, .Pitch = 0.3f });

    PawnOperations pawns(world, w.Clock);
    ASSERT_EQ(pawns.ReturnToStart({}, aimer), VerbAdmission::Accepted);
    EXPECT_NEAR(world.TryGet<LookOrientation>(aimer)->Yaw, kFaces, 1e-5f);
    EXPECT_FLOAT_EQ(world.TryGet<LookOrientation>(aimer)->Pitch, 0.3f);
    const Quatf stands = world.TryGet<LocalTransform>(aimer)->Value.Rotation;
    EXPECT_NEAR(StandingYaw(onAWall, stands), kFaces, 1e-5f);
    EXPECT_LT((stands.RotateVector(Vec3d::Up()) - UpOf(onAWall)).Magnitude(), 1.0e-5f);
}

TEST(PlayerStart, AStartOnAWallFacesABodyWithoutGravityAlongTheSameHeadingInTheWorld)
{
    StartWorld w;
    World& world = w.Entities();
    const GravityFrame onAWall{ *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f))) };
    const Quatf turned = StandingRotation(onAWall, 0.7f);
    const EntityId start = w.Place(0x20, Vec3d(1.0f, 1.0f, 6.0f), true, true, StoragePartitionId::Default(), turned);
    world.AddComponent<GravityFrame>(start, onAWall);
    const EntityId floats = w.Place(0x41, Vec3d(2.0f, -40.0f, 3.0f), false, false);

    PawnOperations pawns(world, w.Clock);
    ASSERT_EQ(pawns.ReturnToStart({}, floats), VerbAdmission::Accepted);
    const Quatf stands = world.TryGet<LocalTransform>(floats)->Value.Rotation;
    EXPECT_TRUE(KeepsWorldUp(stands));
    EXPECT_NEAR(YawOfRotation(stands), YawOfRotation(turned), 1e-5f);
}

TEST(PlayerStart, ReturnToStartIsRefusedWithNoStart)
{
    StartWorld w;
    const EntityId walker = w.Place(0x41, Vec3d(0.0f, -40.0f, 0.0f), false, false);
    PawnOperations pawns(w.Entities(), w.Clock);
    EXPECT_EQ(pawns.ReturnToStart({}, walker), VerbAdmission::Refused);
}

TEST(PlayerStart, AStartSaysWhichWayIsDownForWhoeverIsPutThere)
{
    StartWorld w;
    World& world = w.Entities();
    const Quatf ontoAWall = *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f)));
    const EntityId start = w.Place(0x20, Vec3d(1.0f, 1.0f, 6.0f), true, true);
    EXPECT_EQ(PlayerStartPlace(world, *w.Log).Frame.Rotation, Quatf::Identity());

    const EntityId walker = w.Place(0x41, Vec3d(2.0f, -40.0f, 3.0f), false, false);
    world.AddComponent<GravityFrame>(walker, GravityFrame{});
    world.AddComponent<GravityFrame>(start, GravityFrame{});
    ASSERT_TRUE(SetGravityFrame(world, start, ontoAWall, { "test" }));
    EXPECT_EQ(PlayerStartPlace(world, *w.Log).Frame.Rotation, ontoAWall);

    PawnOperations pawns(world, w.Clock);
    VerbInvocation asked;
    asked.Tick = 40;
    ASSERT_EQ(pawns.ReturnToStart(asked, walker), VerbAdmission::Accepted);
    const GravityFrameChange* told = LastGravityFrameChange(world, walker);
    ASSERT_NE(told, nullptr);
    EXPECT_EQ(told->Tick, 40u);
    EXPECT_EQ(told->Source, start);
    EXPECT_EQ(world.TryGet<GravityFrame>(walker)->Rotation, ontoAWall);
    EXPECT_LT((world.TryGet<LocalTransform>(walker)->Value.Rotation.RotateVector(Vec3d::Up())
               - GravityOf(world, start).Up).Magnitude(), 1.0e-5f) << "it stands there";

    // One that ends on a wall is put back on the floor the start stands on.
    ASSERT_TRUE(SetGravityFrame(world, start, Quatf::Identity(), { "test" }));
    ASSERT_EQ(pawns.ReturnToStart({}, walker), VerbAdmission::Accepted);
    EXPECT_TRUE(FallsAsTheWorldDoes(world, walker));
    EXPECT_LT((world.TryGet<LocalTransform>(walker)->Value.Rotation.RotateVector(Vec3d::Up()) - Vec3d::Up()).Magnitude(), 1.0e-5f);
}
