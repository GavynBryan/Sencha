#include <ecs/WorldComponentSchema.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <net/ReplicationLayout.h>
#include <physics/PhysicsRegistration.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/held/Held.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossesZones.h>
#include <zone/DockCrossing.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionIndex.h>
#include <zone/ZoneMembership.h>
#include <zone/ZonePlacement.h>
#include <zone/ZoneRules.h>
#include <zone_rules/EngineZoneRules.h>

#include "AllocationCounter.h"
#include "ZoneDockFixture.h"

#include <gtest/gtest.h>

#include <iterator>
#include <utility>
#include <vector>

namespace
{
    constexpr ZoneId kA{ 1 };
    constexpr ZoneId kB{ 2 };
    constexpr ZoneId kC{ 3 };
    constexpr DockId kFirstDock{ 0x101 };
    constexpr ZoneParticipation kThinking{ .Visible = true, .Physics = true, .Logic = true };

    // A | B at x = 0, B | C at x = 4, with bounds that overlap a metre either
    // side of each plane, as real zones' bounds do.
    WorldPartitionManifest LineOfThree()
    {
        WorldPartitionManifest manifest;
        const float edges[] = { -20.0f, 0.0f, 4.0f, 20.0f };
        for (std::uint64_t zone = 1; zone <= 3; ++zone)
        {
            ZoneHeader header;
            header.Id = ZoneId{ zone };
            header.Bounds = Aabb3d::FromMinMax(Vec3d{ edges[zone - 1] - 1.0f, -5, -5 },
                                               Vec3d{ edges[zone] + 1.0f, 5, 5 });
            manifest.Zones.push_back(header);
        }
        AddFixtureDockPair(manifest, kFirstDock.Value, kA, kB, Vec3d{ 0, 0, 0 });
        AddFixtureDockPair(manifest, 0x102, kB, kC, Vec3d{ 4, 0, 0 });
        return manifest;
    }

    struct Tables
    {
        Tables()
        {
            ComponentRegistrar registrar(&Schema, &Serializers, &Layout);
            RegisterEngineComponents(registrar);
            Schema.Seal();
            Layout.Seal();
        }

        ComponentSerializerRegistry Serializers;
        WorldComponentSchema Schema;
        ReplicationLayout Layout;
    };

    class ZoneMembership : public ::testing::Test, protected Tables
    {
    protected:
        ZoneMembership()
            : Runtime(Schema)
        {
            RegisterEngineZoneRules(Entities());
            UseManifest(LineOfThree());
            for (const ZoneId zone : { kA, kB, kC })
                (void)Runtime.AttachZone(zone, kThinking);
            Settle();
        }

        void UseManifest(const WorldPartitionManifest& manifest)
        {
            Manifest = manifest;
            Index = WorldPartitionIndex::Build(Manifest);
        }

        void Settle()
        {
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
        }

        World& Entities() { return Runtime.Entities(); }
        ZoneTraversalTable& Table() { return EnsureZoneTraversalTable(Entities()); }
        StoragePartitionId PartitionOf(ZoneId zone) { return Runtime.FindZone(zone)->Partition; }

        void Tick()
        {
            const FrameZoneView& view = Runtime.BuildFrameView();
            Table().Advance(Runtime, Index, view);
            Runtime.EndFrameView();
        }

        EntityId Placed(ZoneId zone, Vec3d position)
        {
            const EntityId entity = Entities().CreateEntity(PartitionOf(zone));
            Transform3f pose = Transform3f::Identity();
            pose.Position = position;
            Entities().AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            Entities().AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            return entity;
        }

        EntityId Crate(ZoneId zone, Vec3d position, BodyMotion motion = BodyMotion::Dynamic)
        {
            const EntityId crate = Placed(zone, position);
            Entities().AddComponent<RigidBody>(crate, RigidBody{ .Motion = motion });
            return crate;
        }

        EntityId Character(ZoneId zone, Vec3d position, bool crosses = false)
        {
            const EntityId character = Placed(zone, position);
            Entities().AddComponent<CharacterMovement>(character, CharacterMovement{});
            Entities().AddComponent<CharacterController>(character, CharacterController{});
            if (crosses)
                Entities().AddComponent<CrossesZones>(character);
            return character;
        }

        void MoveTo(EntityId entity, Vec3d position)
        {
            Entities().TryGet<LocalTransform>(entity)->Value.Position = position;
            Entities().TryGet<WorldTransform>(entity)->Value.Position = position;
        }

        float XOf(EntityId entity) { return Entities().TryGet<WorldTransform>(entity)->Value.Position.X; }

        bool In(EntityId entity, ZoneId zone) { return Runtime.ZoneOf(entity) == zone; }

        // Every child shares its parent's partition.
        bool ChildrenWithTheirParents()
        {
            bool held = true;
            std::as_const(Entities()).ForEachComponent<Parent>([&](EntityId child, const Parent& parent) {
                held = held && Entities().GetEntityPartition(child) == Entities().GetEntityPartition(parent.Entity);
            });
            return held;
        }

        RuntimeWorld Runtime;
        WorldPartitionManifest Manifest;
        WorldPartitionIndex Index;
    };
}

TEST_F(ZoneMembership, ACharactersCrossingRowIsItsOwnAndReadingItAllocatesNothing)
{
    const EntityId narrow = Character(kA, Vec3d{ -5, 0, 0 });
    const EntityId wide = Character(kA, Vec3d{ -4, 0, 0 });
    Entities().TryGet<CharacterController>(narrow)->Radius = 0.25f;
    Entities().TryGet<CharacterController>(wide)->Radius = 0.75f;
    const ZoneRules& rules = Entities().GetResource<ZoneRules>();
    (void)ClassifyZoneCrossing(Entities(), rules, narrow);

    const std::size_t before = AllocationCount();
    const ZoneCrossingRow first = ClassifyZoneCrossing(Entities(), rules, narrow);
    const ZoneCrossingRow second = ClassifyZoneCrossing(Entities(), rules, wide);
    EXPECT_EQ(AllocationCount(), before);

    EXPECT_EQ(first.Rule, ZoneCrossingRule::HomeBound);
    EXPECT_FLOAT_EQ(first.CapsuleRadius, 0.25f);
    EXPECT_FLOAT_EQ(second.CapsuleRadius, 0.75f);
}

TEST_F(ZoneMembership, ACrateMovedThroughADockBelongsToTheZoneItEnteredAndIsStillOneLiveEntity)
{
    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ 1, 0, 0 });
    Tick();

    EXPECT_TRUE(Entities().IsAlive(crate)) << "the crossing kept the entity, not a copy";
    EXPECT_TRUE(In(crate, kB));
    EXPECT_EQ(Table().LastTick().Transfers, 1u);
}

TEST_F(ZoneMembership, ACratePushedBackAndForthIsInTheZoneItIsInAfterEveryTrip)
{
    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    for (int trip = 1; trip <= 6; ++trip)
    {
        const bool outward = trip % 2 == 1;
        MoveTo(crate, Vec3d{ outward ? 1.0f : -1.0f, 0, 0 });
        Tick();
        EXPECT_TRUE(In(crate, outward ? kB : kA)) << "trip " << trip;
    }
    EXPECT_TRUE(Entities().IsAlive(crate));
}

TEST_F(ZoneMembership, OneTickThroughTwoDocksEndsInTheZoneBeyondBoth)
{
    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ 5, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kC));
}

TEST_F(ZoneMembership, StandingInsideTheNextZonesBoundsChangesNothingWithoutCrossingThePlane)
{
    const EntityId crate = Crate(kA, Vec3d{ -3, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ -0.5f, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kA)) << "bounds overlap is not membership";
}

TEST_F(ZoneMembership, AOneWayDockIsCrossedOnlyItsWayAndPutsBackWhatComesTheOtherWay)
{
    WorldPartitionManifest manifest = LineOfThree();
    for (ZoneHeader& zone : manifest.Zones)
        for (DockEndpoint& dock : zone.Docks)
            if (dock.Id == kFirstDock)
                dock.Directions = DockDirectionAToB;
    UseManifest(manifest);

    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ 1, 0, 0 });
    Tick();
    ASSERT_TRUE(In(crate, kB));
    MoveTo(crate, Vec3d{ 3, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ -1, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kB)) << "the dock lets nothing back the other way";
    EXPECT_GT(XOf(crate), 0.0f) << "a passage the wrong way is put back on its own side, like a closed gate";
    EXPECT_EQ(Table().LastTick().Placements, 1u);
}

TEST_F(ZoneMembership, ACharacterThatMayCrossIsPutBackFromTheClosedSideOfAOneWayDock)
{
    WorldPartitionManifest manifest = LineOfThree();
    for (ZoneHeader& zone : manifest.Zones)
        for (DockEndpoint& dock : zone.Docks)
            if (dock.Id == kFirstDock)
                dock.Directions = DockDirectionAToB;
    UseManifest(manifest);

    const EntityId stalker = Character(kB, Vec3d{ 1, 0, 0 }, true);
    Tick();
    MoveTo(stalker, Vec3d{ -0.5f, 0, 0 });
    Tick();
    EXPECT_TRUE(In(stalker, kB));
    EXPECT_GT(XOf(stalker), CharacterController{}.Radius) << "the capsule is wholly back on its own side";
}

TEST_F(ZoneMembership, AClosedGateDecidesNothingAboutMembership)
{
    const EntityId gate = Entities().CreateEntity(PartitionOf(kA));
    Entities().AddComponent<DockGateBinding>(gate, DockGateBinding{ kFirstDock });
    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ -0.1f, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kA)) << "held short of the plane by the gate's body";
    MoveTo(crate, Vec3d{ 1, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kB)) << "once through the plane it is in the next zone, gate or not";
}

TEST_F(ZoneMembership, ACharacterThatMayNotCrossIsPutBackOnItsSideOfThePlane)
{
    const EntityId monster = Character(kA, Vec3d{ -1, 0, 0 });
    Tick();
    MoveTo(monster, Vec3d{ 0.4f, 0, 0 });
    Tick();

    EXPECT_TRUE(In(monster, kA));
    EXPECT_LT(XOf(monster), -CharacterController{}.Radius) << "the capsule is wholly on its own side";
    EXPECT_EQ(Entities().TryGet<LocalTransform>(monster)->Value.Position.X, XOf(monster));
    EXPECT_EQ(Table().LastTick().Placements, 1u);
}

TEST_F(ZoneMembership, AMonsterDrivenAtTheDoorwayNeverPassesItAndStaysInItsZone)
{
    const EntityId monster = Character(kA, Vec3d{ -3, 0, 0 });
    Tick();
    float farthest = -1e9f;
    for (int step = 0; step < 40; ++step)
    {
        MoveTo(monster, Vec3d{ XOf(monster) + 0.25f, 0, 0 });
        Tick();
        farthest = std::max(farthest, XOf(monster));
        ASSERT_TRUE(In(monster, kA)) << "step " << step;
    }
    EXPECT_LE(farthest, 0.0f) << "its centre never passed the plane";
}

TEST_F(ZoneMembership, ACharacterThatMayCrossChangesZoneAndWhatHangsOffItGoesWithIt)
{
    const EntityId stalker = Character(kA, Vec3d{ -1, 0, 0 }, true);
    const EntityId hand = Placed(kA, Vec3d{ -1, 1, 0 });
    Entities().AddComponent<Parent>(hand, Parent{ stalker });
    const EntityId claw = Placed(kA, Vec3d{ -1, 1.5f, 0 });
    Entities().AddComponent<Parent>(claw, Parent{ hand });
    Tick();
    MoveTo(stalker, Vec3d{ 1, 0, 0 });
    Tick();

    EXPECT_TRUE(In(stalker, kB));
    EXPECT_TRUE(In(hand, kB));
    EXPECT_TRUE(In(claw, kB));
    EXPECT_TRUE(ChildrenWithTheirParents());
}

TEST_F(ZoneMembership, AnythingTaggedCrossesHoweverItIsMoved)
{
    const EntityId npc = Placed(kA, Vec3d{ -1, 0, 0 });
    Entities().AddComponent<CrossesZones>(npc);
    Tick();
    MoveTo(npc, Vec3d{ 1, 0, 0 });
    Tick();
    EXPECT_TRUE(In(npc, kB));
}

TEST_F(ZoneMembership, KinematicAndStaticBodiesAndUntaggedEntitiesNeverChangeZone)
{
    const EntityId lift = Crate(kA, Vec3d{ -1, 0, 0 }, BodyMotion::Kinematic);
    const EntityId wall = Crate(kA, Vec3d{ -1, 1, 0 }, BodyMotion::Static);
    const EntityId lamp = Placed(kA, Vec3d{ -1, 2, 0 });
    Tick();
    for (const EntityId entity : { lift, wall, lamp })
        MoveTo(entity, Vec3d{ 1, XOf(entity), 0 });
    Tick();
    EXPECT_TRUE(In(lift, kA));
    EXPECT_TRUE(In(wall, kA));
    EXPECT_TRUE(In(lamp, kA));
    EXPECT_EQ(Table().LastTick().Candidates, 0u);
}

TEST_F(ZoneMembership, AProjectileStaysStoredInTheZoneItWasLaunchedIn)
{
    const EntityId flying = Placed(kA, Vec3d{ -1, 0, 0 });
    Entities().AddComponent<ProjectileFlight>(flying, ProjectileFlight{});
    Tick();
    MoveTo(flying, Vec3d{ 1, 0, 0 });
    Tick();
    EXPECT_TRUE(In(flying, kA));
    EXPECT_EQ(Table().LastTick().Candidates, 0u);
}

TEST_F(ZoneMembership, ASeededEntityCrossesOnItsFirstTickAndAnUnseededOneIsCountedAndMissed)
{
    const EntityId seeded = Placed(kA, Vec3d{ 1, 0, 0 });
    Entities().AddComponent<CrossesZones>(seeded);
    SeedZoneTraversal(Entities(), seeded, Vec3d{ -1, 0, 0 });
    const EntityId unseeded = Placed(kA, Vec3d{ 1, 1, 0 });
    Entities().AddComponent<CrossesZones>(unseeded);
    Tick();

    EXPECT_TRUE(In(seeded, kB));
    EXPECT_TRUE(In(unseeded, kA));
    EXPECT_EQ(Table().LastTick().Unseeded, 1u);
}

TEST_F(ZoneMembership, ACharacterThatMayCrossIsPutBackFromAZoneWhereItsLogicWouldStop)
{
    ASSERT_TRUE(Runtime.RequestParticipation(kB, ZoneParticipation{ .Visible = true, .Physics = true }));
    Settle();
    const EntityId stalker = Character(kA, Vec3d{ -1, 0, 0 }, true);
    const EntityId crate = Crate(kA, Vec3d{ -1, 1, 0 });
    Tick();
    MoveTo(stalker, Vec3d{ 1, 0, 0 });
    MoveTo(crate, Vec3d{ 1, 1, 0 });
    Tick();
    EXPECT_TRUE(In(stalker, kA));
    EXPECT_LT(XOf(stalker), 0.0f);
    EXPECT_TRUE(In(crate, kB)) << "a crate has no logic to stop";
}

TEST_F(ZoneMembership, AnUnreadyDestinationPutsTheCrateBackUntilTheTickItGainsPhysics)
{
    ASSERT_TRUE(Runtime.RequestParticipation(kB, ZoneParticipation{ .Visible = true }));
    Settle();
    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ 1, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kA));
    EXPECT_LT(XOf(crate), 0.0f);

    ASSERT_TRUE(Runtime.RequestParticipation(kB, kThinking));
    Settle();
    MoveTo(crate, Vec3d{ 1, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kB));
}

TEST_F(ZoneMembership, AStaticPopulationIsNeverPlaneTested)
{
    for (int i = 0; i < 256; ++i)
    {
        (void)Placed(kA, Vec3d{ -1, static_cast<float>(i), 0 });
        (void)Crate(kA, Vec3d{ -2, static_cast<float>(i), 0 }, BodyMotion::Static);
    }
    Tick();
    Tick();
    EXPECT_EQ(Table().LastTick().Candidates, 0u);
    EXPECT_EQ(Table().LastTick().PlaneTests, 0u);
}

TEST_F(ZoneMembership, PlaneTestsScaleWithTheMoversAndNotWithWhatStandsStill)
{
    const auto planeTestsWith = [&](int movers, int resting) {
        std::vector<EntityId> moving;
        for (int i = 0; i < movers; ++i)
            moving.push_back(Crate(kB, Vec3d{ 1, static_cast<float>(i), 0 }));
        for (int i = 0; i < resting; ++i)
            (void)Crate(kB, Vec3d{ 2, static_cast<float>(i), 0 });
        Tick();
        for (const EntityId crate : moving)
            MoveTo(crate, Vec3d{ 1.5f, Entities().TryGet<WorldTransform>(crate)->Value.Position.Y, 0 });
        Tick();
        const std::uint32_t tests = Table().LastTick().PlaneTests;
        for (const EntityId crate : moving)
            Entities().DestroyEntity(crate);
        return tests;
    };
    const std::size_t docksOfB = Index.DocksFrom(kB).size();
    EXPECT_EQ(planeTestsWith(8, 0), 8 * docksOfB);
    EXPECT_EQ(planeTestsWith(16, 64), 16 * docksOfB);
}

TEST_F(ZoneMembership, ACharacterPlacedAcrossADockIsNotSweptAsIfItWalkedThere)
{
    const EntityId monster = Character(kA, Vec3d{ -1, 0, 0 });
    Tick();
    ASSERT_EQ(PlaceEntity(Entities(), monster, Vec3d{ 2, 0, 0 }), PlacementOutcome::Placed);
    Tick();

    EXPECT_EQ(XOf(monster), 2.0f) << "the placement was undone as a walk through the dock";
    EXPECT_TRUE(In(monster, kA)) << "a placement never changes membership";
    EXPECT_EQ(Table().LastTick().Placements, 0u);
    EXPECT_EQ(Table().LastTick().Swept, 0u);

    MoveTo(monster, Vec3d{ 2.5f, 0, 0 });
    Tick();
    EXPECT_EQ(XOf(monster), 2.5f) << "it moves on from where it was placed";
}

TEST_F(ZoneMembership, ACratePlacedAcrossTwoDocksStaysInItsZone)
{
    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    ASSERT_EQ(PlaceEntity(Entities(), crate, Vec3d{ 10, 0, 0 }), PlacementOutcome::Placed);
    Tick();

    EXPECT_TRUE(In(crate, kA)) << "the straight line from where it was decided its zone";
    EXPECT_EQ(Table().LastTick().Transfers, 0u);
}

TEST_F(ZoneMembership, AnEntityCrossingMoreDocksThanTheCapInOneTickStopsInTheLastZoneReachedAndIsCounted)
{
    WorldPartitionManifest manifest;
    for (std::uint64_t zone = 1; zone <= 7; ++zone)
    {
        ZoneHeader header;
        header.Id = ZoneId{ zone };
        manifest.Zones.push_back(header);
    }
    for (std::uint64_t zone = 1; zone < 7; ++zone)
        AddFixtureDockPair(manifest, 0x200 + zone, ZoneId{ zone }, ZoneId{ zone + 1 },
                           Vec3d{ static_cast<float>(zone - 1), 0, 0 });
    UseManifest(manifest);
    for (std::uint64_t zone = 4; zone <= 7; ++zone)
        (void)Runtime.AttachZone(ZoneId{ zone }, kThinking);
    Settle();

    const EntityId crate = Crate(kA, Vec3d{ -0.5f, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ 5.5f, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, ZoneId{ 1 + kMaxDockCrossingsPerSweep }));
    EXPECT_EQ(Table().LastTick().CapReached, 1u);
    EXPECT_EQ(Table().CapReachedTotal(), 1u);
}

TEST_F(ZoneMembership, WhatAnNpcThatWalkedIntoTheNextZoneDropsLiesInThatZone)
{
    const EntityId npc = Character(kA, Vec3d{ -1, 0, 0 }, true);
    Tick();
    MoveTo(npc, Vec3d{ 1, 0, 0 });
    Tick();
    ASSERT_TRUE(In(npc, kB));
    EXPECT_EQ(ZonePartitionOf(Entities(), npc, Vec3d{ 1, 0, 0 }), PartitionOf(kB));
}

TEST_F(ZoneMembership, AClientNeverSweeps)
{
    Entities().SetResource(SimulationAuthority{ .Authoritative = false });
    const EntityId crate = Crate(kA, Vec3d{ -1, 0, 0 });
    Tick();
    MoveTo(crate, Vec3d{ 1, 0, 0 });
    Tick();
    EXPECT_TRUE(In(crate, kA));
}

TEST_F(ZoneMembership, ATransferRefusesWhatCannotChangeZoneOnItsOwnAndSaysWhy)
{
    World& entities = Entities();
    const EntityId root = entities.CreateEntity(PartitionOf(kA));
    const EntityId child = entities.CreateEntity(PartitionOf(kA));
    entities.AddComponent<Parent>(child, Parent{ root });
    const EntityId record = entities.CreateEntity(PartitionOf(kA));
    entities.AddComponent<Held>(record, Held{});
    const EntityId gone = entities.CreateEntity(PartitionOf(kA));
    entities.DestroyEntity(gone);
    const EntityId stays = entities.CreateEntity(PartitionOf(kA));

    const ZoneTransfer transfers[] = {
        { root, kB }, { child, kB }, { record, kB }, { gone, kB }, { stays, ZoneId{ 9 } }, { stays, kA },
    };
    ZoneTransferOutcome outcomes[std::size(transfers)];
    Runtime.MoveEntitiesToZones(transfers, outcomes);

    EXPECT_EQ(outcomes[0], ZoneTransferOutcome::Moved);
    EXPECT_EQ(outcomes[1], ZoneTransferOutcome::Parented);
    EXPECT_EQ(outcomes[2], ZoneTransferOutcome::Held);
    EXPECT_EQ(outcomes[3], ZoneTransferOutcome::Gone);
    EXPECT_EQ(outcomes[4], ZoneTransferOutcome::DestinationNotResident);
    EXPECT_EQ(outcomes[5], ZoneTransferOutcome::AlreadyThere);
    EXPECT_TRUE(In(child, kB)) << "the child followed its parent";
    EXPECT_TRUE(In(record, kA));
}

TEST_F(ZoneMembership, AMoveIntoThePersistentPartitionIsTheSameTransferWithTheSameRefusals)
{
    World& entities = Entities();
    const EntityId root = entities.CreateEntity(PartitionOf(kA));
    const EntityId child = entities.CreateEntity(PartitionOf(kA));
    entities.AddComponent<Parent>(child, Parent{ root });
    const EntityId record = entities.CreateEntity(PartitionOf(kA));
    entities.AddComponent<Held>(record, Held{});

    EXPECT_FALSE(Runtime.MoveEntityToPersistent(child)) << "a child left its parent's partition on its own";
    EXPECT_FALSE(Runtime.MoveEntityToPersistent(record)) << "a held record left its holder's partition on its own";
    EXPECT_TRUE(In(child, kA));
    EXPECT_TRUE(In(record, kA));

    const ZoneTransfer persistent[] = { { root, ZoneId{} } };
    ZoneTransferOutcome outcome[1];
    Runtime.MoveEntitiesToZones(persistent, outcome);
    EXPECT_EQ(outcome[0], ZoneTransferOutcome::Moved);
    EXPECT_EQ(entities.GetEntityPartition(root), PersistentStoragePartition);
    EXPECT_EQ(entities.GetEntityPartition(child), PersistentStoragePartition) << "the child did not follow its parent";
}
