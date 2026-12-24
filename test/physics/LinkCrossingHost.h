#pragma once

#include "../support/CapturedLog.h"

// A runtime world with physics, local collision sets, a mover pool and the
// traversal system, stepped by hand in the order the engine's frame steps them.

#include <app/GameContexts.h>
#include <app/LinkTraversalSystem.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <debug/DebugLines.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/WorldComponentSchema.h>
#include <input/InputFrame.h>
#include <math/Angle.h>
#include <movement/CharacterTickStep.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/LinkCrossing.h>
#include <physics/BodiesAtApertures.h>
#include <physics/CharacterMoverPool.h>
#include <physics/CollisionShapeCache.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/GravityFrame.h>
#include <world/WorldGravity.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/RelocationRules.h>
#include <world/relocation/RelocationSerial.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>
#include <zone/ResolvedLinksSystem.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZonePackageImporter.h>
#include <zone_rules/EngineZoneRules.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace LinkCrossingTest
{
    inline constexpr float kDt = 1.0f / 60.0f;
    inline constexpr ZoneParticipation kPlayed{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };

    inline WorldComponentSchema EngineSchema()
    {
        WorldComponentSchema schema;
        ComponentSerializerRegistry serializers;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    struct LinkCrossingHost
    {
        explicit LinkCrossingHost(const PhysicsWorldConfig& physicsConfig = {})
            : Schema(EngineSchema())
            , Runtime(Schema)
            , Physics(physicsConfig)
            , Sets(Physics, Shapes)
            , AtApertures(Physics, Sets)
            , Movers(Physics, &Sets)
            , Bodies(Physics)
            , Lines(Logging.AddSink<CapturedLog>())
            , LinkResolution(Runtime, &Console, nullptr)
            , Traversal(Runtime, Services())
        {
            Physics.SetShapeCache(&Shapes);
            Sets.SetLog(&Logging.GetLogger<LocalCollisionSets>());
            World& world = Runtime.Entities();
            InstallMovementVocabulary(world);
            InstallPhysicsBackendRelocation(world, Physics, Movers);
            RegisterEngineZoneRules(world);
            Partitions.Add(PersistentStoragePartition);
        }

        LinkTraversalSystem::Services Services()
        {
            LinkTraversalSystem::Services services;
            services.Movers = &Movers;
            services.Physics = &Physics;
            services.Bodies = &Bodies;
            services.AtApertures = &AtApertures;
            services.Console = &Console;
            services.Log = &Logging.GetLogger<LinkTraversalSystem>();
            return services;
        }

        void Import(ZoneId zone, const EntityBuildPackage& package)
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, package, kPlayed, &error)) << error.Message;
            MakeResident(zone);
        }

        // A package holding serialized payloads, as a cooked scene reads into one.
        void Import(ZoneId zone, const EntityBuildPackage& package, const ComponentSerializerRegistry& serializers)
        {
            SceneSerializationContext sceneContext(Logging);
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, package, serializers, sceneContext, kPlayed, &error))
                << error.Message;
            MakeResident(zone);
        }

        void MakeResident(ZoneId zone)
        {
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
            Partitions.Add(PartitionOf(zone));
        }

        void ImportLinks(const EntityBuildPackage& links)
        {
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(Runtime.Entities(), Schema, links, PersistentStoragePartition,
                                                   ZoneStateScope{}, &error))
                << error.Message;
            Resolve();
        }

        void ImportLinks(const EntityBuildPackage& links, const ComponentSerializerRegistry& serializers)
        {
            SceneSerializationContext sceneContext(Logging);
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(Runtime.Entities(), Schema, links, PersistentStoragePartition,
                                                   ZoneStateScope{}, serializers, sceneContext, &error))
                << error.Message;
            Resolve();
        }

        // What a frame does before its ticks: links resolve, then their sets follow.
        void Resolve()
        {
            Runtime.Entities().GetResource<ResolvedLinks>().Update(Runtime);
            Traversal.ReconcileLocalCollision();
            Traversal.WatchApertures();
        }

        // A frame before its ticks as the engine runs it: both link systems' PreSimulate, in the engine's order.
        void PreSimulate()
        {
            EngineConfig config;
            RuntimeFrameLoop loop;
            InputFrame input;
            PreSimulateContext context{ config, loop, input, Runtime.Entities(), Partitions };
            LinkResolution.PreSimulate(context);
            Traversal.PreSimulate(context);
        }

        void SetDebugDraw(std::string_view cvar, bool draw)
        {
            CVarMetadata* found = Console.FindCVar(cvar);
            ASSERT_NE(found, nullptr) << cvar;
            found->CurrentValue = draw;
        }

        // The lines a channel holds now; none when nothing has ever drawn.
        bool Draws(std::string_view channel)
        {
            World& world = Runtime.Entities();
            if (!world.HasResource<DebugLineChannels>())
                return false;
            DebugLineChannels& channels = world.GetResource<DebugLineChannels>();
            return !channels.Lines(channels.Channel(channel)).Empty();
        }

        void AuthorLink(const WorldLink& link)
        {
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link));
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(Runtime.Entities(), Schema, links, PersistentStoragePartition,
                                                   ZoneStateScope{}, &error))
                << error.Message;
        }

        void DestroyLinks()
        {
            World& world = Runtime.Entities();
            std::vector<EntityId> links;
            world.ForEachComponent<WorldLink>([&](EntityId entity, const WorldLink&) { links.push_back(entity); });
            for (const EntityId link : links)
                world.DestroyEntity(link);
        }

        void SetParticipation(ZoneId zone, ZoneParticipation participation)
        {
            ASSERT_TRUE(Runtime.RequestParticipation(zone, participation));
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
            Resolve();
        }

        StoragePartitionId PartitionOf(ZoneId zone) { return Runtime.FindZone(zone)->Partition; }

        EntityId Character(const Vec3d& centre, StoragePartitionId partition)
        {
            World& world = Runtime.Entities();
            const Transform3f pose{ centre, Quatf::Identity(), Vec3d::One() };
            const EntityId character = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(character, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(character, WorldTransform{ pose });
            world.AddComponent<CharacterController>(character, CharacterController{});
            world.AddComponent<CharacterMovement>(
                character, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
            return character;
        }

        // One bulk physics tick: sets built, the request, the sweep, then the crossing judged after it.
        void Tick(EntityId character, const Vec3d& velocity)
        {
            Tick(std::span(&character, 1), [&](EntityId) { return velocity; });
        }

        template <typename VelocityOf>
        void Tick(std::span<const EntityId> characters, const VelocityOf& velocityOf)
        {
            World& world = Runtime.Entities();
            Movers.Reconcile(world, Partitions);
            Bodies.SyncToPhysics(world, Partitions, kDt);
            (void)Sets.BuildPending();
            for (const EntityId character : characters)
                if (MotionRequest* request = world.TryGet<MotionRequest>(character))
                {
                    request->Velocity = velocityOf(character);
                    request->UpAxis = GravityOf(world, character).Up;
                }
            Movers.Drive(world, Partitions, kDt);
            Traversal.CrossRecordedSweeps();
            Traversal.Drain();
            Traversal.RescueStranded();
        }

        // A dynamic body in the room's zone.
        EntityId Body(const CollisionShape& shape, const Transform3f& pose, const RigidBody& body, ZoneId zone)
        {
            World& world = Runtime.Entities();
            const EntityId entity = world.CreateEntity(PartitionOf(zone));
            world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            world.AddComponent<Collider>(entity, Collider{ shape });
            world.AddComponent<RigidBody>(entity, body);
            return entity;
        }

        // One physics step in the order PhysicsStepSystem takes it, then the crossings it made.
        void StepBodies()
        {
            World& world = Runtime.Entities();
            Physics.SetGravity(WorldGravityOf(world).Acceleration());
            Bodies.SyncToPhysics(world, Partitions, kDt);
            (void)Sets.BuildPending();
            AtApertures.BeforeStep(world, kDt);
            Physics.Step(kDt);
            Bodies.SyncFromPhysics(world, Partitions);
            AtApertures.AfterStep();
            Traversal.CrossBodies();
            Traversal.Drain();
        }

        PhysicsBodyId BodyOf(EntityId entity)
        {
            return std::as_const(Runtime.Entities()).TryGet<PhysicsBodyLink>(entity)->Body;
        }

        Vec3d VelocityOf(EntityId entity) { return Physics.GetLinearVelocity(BodyOf(entity)); }

        Vec3d Centre(EntityId character)
        {
            return std::as_const(Runtime.Entities()).TryGet<LocalTransform>(character)->Value.Position;
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
        CollisionShapeCache Shapes;
        PhysicsWorld Physics;
        LocalCollisionSets Sets;
        BodiesAtApertures AtApertures;
        CharacterMoverPool Movers;
        RigidBodyBinding Bodies;
        LoggingProvider Logging;
        CapturedLog& Lines;
        ConsoleRegistry Console;
        ResolvedLinksSystem LinkResolution;
        LinkTraversalSystem Traversal;
        StoragePartitionSet Partitions;
    };

    inline constexpr ZoneId kRoom{ 0x81 };
    inline constexpr ZoneId kHall{ 0x82 };
    inline constexpr LinkId kDoor{ 0xe1 };
    inline constexpr PersistentEntityId kRoomAperture{ 0x10 };
    inline constexpr PersistentEntityId kHallAperture{ 0x20 };
    inline constexpr ZoneId kAlcove{ 0x83 };
    inline constexpr ZoneId kAnnex{ 0x84 };
    inline constexpr LinkId kWindow{ 0xe2 };
    inline constexpr PersistentEntityId kAlcoveAperture{ 0x30 };
    inline constexpr PersistentEntityId kAnnexAperture{ 0x40 };

    inline EntityBuildPackage ApertureFacing(PersistentEntityId id, const Vec3d& position, const Quatf& facing,
                                             const Vec2d& mouth)
    {
        EntityBuildPackage package;
        const PackageEntityId entity = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { id }));
        EXPECT_TRUE(package.SetPersistentId(entity, id));
        EXPECT_TRUE(package.AddComponent<LocalTransform>(
            entity, LocalTransform{ Transform3f{ position, facing, Vec3d::One() } }));
        EXPECT_TRUE(package.AddComponent<LinkAperture>(entity, LinkAperture{ mouth }));
        return package;
    }

    inline EntityBuildPackage ApertureAt(PersistentEntityId id, const Vec3d& position, float yawDegrees)
    {
        return ApertureFacing(id, position, Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees)),
                              Vec2d{ 1.0f, 2.0f });
    }

    inline PhysicsBodyId AddStaticBox(PhysicsWorld& physics, const Vec3d& halfExtents, const Vec3d& centre,
                                      EntityId owner = {})
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(halfExtents);
        box.Position = centre;
        box.Motion = BodyMotion::Static;
        box.Layer = CollisionLayer::Static;
        if (owner.IsValid())
            box.UserData = PackEntity(owner);
        return physics.AddBody(box);
    }

    inline PhysicsBodyId AddMovingBox(PhysicsWorld& physics, const Vec3d& halfExtents, const Vec3d& centre)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(halfExtents);
        box.Position = centre;
        box.Motion = BodyMotion::Kinematic;
        box.Layer = CollisionLayer::Moving;
        return physics.AddBody(box);
    }

    inline WorldLink LinkBetween(LinkId id, ZoneId zoneA, PersistentEntityId apertureA, ZoneId zoneB,
                                 PersistentEntityId apertureB)
    {
        WorldLink link;
        link.Id = id;
        link.ZoneA = zoneA;
        link.ZoneB = zoneB;
        link.EndpointA.Target = apertureA;
        link.EndpointB.Target = apertureB;
        return link;
    }

    enum class Around : std::uint8_t
    {
        // No static geometry at all: open space on both sides.
        Open,
        // A floor under each door that runs on behind it, and nothing else.
        OpenFloors,
        RoomFloorOnly,
        // Each door set flat on a wall, with floor in front of it and nothing behind.
        FlushWalls,
        // FlushWalls, the room's wall standing EmbeddedBy metres in front of its door's plane.
        EmbeddedWall,
    };

    inline constexpr float EmbeddedBy = 0.02f;

    // The room's door faces -Z at the origin, spanning x -1..1 and y -1..3; the
    // hall's faces -X at x = 40, spanning z -1..1.
    struct DoorWorld : LinkCrossingHost
    {
        explicit DoorWorld(Around around, const PhysicsWorldConfig& physicsConfig = {})
            : LinkCrossingHost(physicsConfig)
        {
            if (around == Around::FlushWalls || around == Around::EmbeddedWall)
            {
                const float embedded = around == Around::EmbeddedWall ? EmbeddedBy : 0.0f;
                (void)AddStaticBox(Physics, Vec3d(4.0f, 0.5f, 2.0f), Vec3d(0.0f, -0.5f, -2.0f - embedded));
                (void)AddStaticBox(Physics, Vec3d(4.0f, 2.5f, 0.1f + embedded * 0.5f),
                                   Vec3d(0.0f, 1.5f, 0.1f - embedded * 0.5f));
                (void)AddStaticBox(Physics, Vec3d(4.0f, 0.5f, 4.0f), Vec3d(36.0f, -0.5f, 0.0f));
                (void)AddStaticBox(Physics, Vec3d(0.1f, 2.5f, 4.0f), Vec3d(40.1f, 1.5f, 0.0f));
            }
            else if (around != Around::Open)
            {
                (void)AddStaticBox(Physics, Vec3d(4.0f, 0.5f, 4.0f), Vec3d(0.0f, -0.5f, 0.0f));
                if (around == Around::OpenFloors)
                    (void)AddStaticBox(Physics, Vec3d(4.0f, 0.5f, 4.0f), Vec3d(36.0f, -0.5f, 0.0f));
            }
            Import(kRoom, ApertureAt(kRoomAperture, Vec3d{ 0, 1, 0 }, 0.0f));
            Import(kHall, ApertureAt(kHallAperture, Vec3d{ 40, 1, 0 }, 90.0f));
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(),
                                                      LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture)));
            ImportLinks(links);
        }

        // A second link whose end stands `ahead` metres in front of the hall's door, facing it.
        void AddWindowFacingTheHallDoor(float ahead)
        {
            Import(kAlcove, ApertureAt(kAlcoveAperture, Vec3d{ 40.0f - ahead, 1, 0 }, -90.0f));
            Import(kAnnex, ApertureAt(kAnnexAperture, Vec3d{ 80, 1, 0 }, 0.0f));
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(
                links.CreateEntity(), LinkBetween(kWindow, kAlcove, kAlcoveAperture, kAnnex, kAnnexAperture)));
            ImportLinks(links);
        }

        // In the room, `velocity`; once carried into the hall, the same turned through the door.
        Vec3d Carried(EntityId character, const Vec3d& velocity)
        {
            return RelocationSerialOf(Runtime.Entities(), character) % 2 == 0
                ? velocity
                : Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor)->AToB.Rotation.RotateVector(velocity);
        }

        // Walks in the direction it is facing, carried through the door when it crosses.
        void WalkForward(EntityId character, int ticks)
        {
            for (int tick = 0; tick < ticks; ++tick)
                Tick(character, Carried(character, Vec3d(0.0f, -2.0f, 3.0f)));
        }

        std::vector<std::string> Warnings() const { return Lines.Warnings(); }
    };

    // One tick of the step a replay runs on `stepped`, and the bulk pass given the same request on `bulk`.
    inline void StepBothWays(LinkCrossingHost& stepped, EntityId replayed, LinkCrossingHost& bulk, EntityId live,
                             const MovementIntent& intent, std::uint64_t tick)
    {
        World& one = stepped.Runtime.Entities();
        World& two = bulk.Runtime.Entities();
        stepped.Movers.Reconcile(one, stepped.Partitions);
        bulk.Movers.Reconcile(two, bulk.Partitions);
        (void)stepped.Sets.BuildPending();
        (void)bulk.Sets.BuildPending();
        const std::uint32_t serialBefore = RelocationSerialOf(one, replayed);
        StepCharacterTick(one, &stepped.Movers, replayed, intent, tick, kDt);
        // The request the sweep ran with: a crossing turned the stored one through the link afterwards.
        MotionRequest request = *std::as_const(one).TryGet<MotionRequest>(replayed);
        if (RelocationSerialOf(one, replayed) != serialBefore)
        {
            const ResolvedLink& door = *one.GetResource<ResolvedLinks>().Find(kDoor);
            const bool arrivedInTheRoom = one.TryGet<LinkCrossing>(replayed)->Entered == DockSide::B;
            request.Velocity = (arrivedInTheRoom ? door.AToB : door.BToA).Rotation.RotateVector(request.Velocity);
            request.UpAxis = Vec3d::Up();
        }
        *two.TryGet<MotionRequest>(live) = request;
        bulk.Movers.Drive(two, bulk.Partitions, kDt);
        bulk.Traversal.CrossRecordedSweeps();
        bulk.Traversal.Drain();
    }
}
