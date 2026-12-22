#include "CapturedLog.h"

#include <authored/VerbInvocation.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/components/CharacterFacts.h>
#include <pawn/PawnKit.h>
#include <pawn/PawnVerbs.h>
#include <pawn/PlayerStart.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cstdint>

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
                       StoragePartitionId partition = StoragePartitionId::Default())
        {
            World& world = Entities();
            const EntityId entity = world.CreateEntity(partition);
            const Transform3f pose{ at, Quatf::Identity(), Vec3d::One() };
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

    const Vec3d start = PlayerStartPosition(w.Entities(), *w.Log);
    EXPECT_EQ(start, Vec3d(1.0f, 1.0f, 6.0f));
    EXPECT_TRUE(w.Captured->Warnings().empty());
}

TEST(PlayerStart, ALevelWithoutOneSpawnsAtTheDefaultAndSaysSo)
{
    StartWorld w;
    (void)w.Place(0x10, Vec3d(5.0f, 0.0f, 0.0f), true, false);

    EXPECT_EQ(PlayerStartPosition(w.Entities(), *w.Log), kDefaultPlayerStart);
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
    EXPECT_EQ(PlayerStartPosition(w.Entities(), *w.Log), Vec3d(7.0f, 1.0f, 0.0f));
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

    PawnOperations pawns(world);
    EXPECT_EQ(pawns.ReturnToStart(walker), VerbAdmission::Accepted);
    EXPECT_EQ(world.TryGet<LocalTransform>(walker)->Value.Position, Vec3d(2.0f, 1.0f, 3.0f))
        << "the start in the character's own zone, not the lower id elsewhere";
    EXPECT_EQ(world.TryGet<KinematicState>(walker)->Velocity, Vec3d::Zero());

    const EntityId elsewhere = w.Place(0x42, Vec3d(0.0f, -40.0f, 0.0f), false, false);
    EXPECT_EQ(pawns.ReturnToStart(elsewhere), VerbAdmission::Accepted);
    EXPECT_EQ(world.TryGet<LocalTransform>(elsewhere)->Value.Position, Vec3d(-9.0f, 1.0f, 0.0f))
        << "with no start in its own zone, wherever the level put one";
}

TEST(PlayerStart, ReturnToStartIsRefusedWithNoStart)
{
    StartWorld w;
    const EntityId walker = w.Place(0x41, Vec3d(0.0f, -40.0f, 0.0f), false, false);
    PawnOperations pawns(w.Entities());
    EXPECT_EQ(pawns.ReturnToStart(walker), VerbAdmission::Refused);
}
