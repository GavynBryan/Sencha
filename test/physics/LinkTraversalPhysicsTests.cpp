// The bulk character pass crossing a link: Drive records its sweeps, the
// traversal system judges them after it, and the mover carries on from the far
// side, finding support again there or falling where there is none.

#include <app/LinkTraversalSystem.h>
#include <core/logging/ILogSink.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/WorldComponentSchema.h>
#include <math/Angle.h>
#include <movement/CharacterTickStep.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/LinkCrossing.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <physics/components/CharacterMoverLink.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/RelocationRules.h>
#include <world/relocation/RelocationSerial.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossesZones.h>
#include <zone/ResolvedLinks.h>
#include <zone_rules/EngineZoneRules.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace
{
    constexpr float kDt = 1.0f / 60.0f;
    const Vec3d kGravity(0.0f, -9.81f, 0.0f);
    constexpr ZoneParticipation kPlayed{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };
    constexpr ZoneId kRoom{ 0x81 };
    constexpr ZoneId kHall{ 0x82 };
    constexpr LinkId kDoor{ 0xe1 };
    constexpr PersistentEntityId kRoomAperture{ 0x10 };
    constexpr PersistentEntityId kHallAperture{ 0x20 };
    constexpr ZoneId kAlcove{ 0x83 };
    constexpr ZoneId kAnnex{ 0x84 };
    constexpr LinkId kWindow{ 0xe2 };
    constexpr PersistentEntityId kAlcoveAperture{ 0x30 };
    constexpr PersistentEntityId kAnnexAperture{ 0x40 };

    WorldComponentSchema EngineSchema()
    {
        WorldComponentSchema schema;
        ComponentSerializerRegistry serializers;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    EntityBuildPackage ApertureAt(PersistentEntityId id, const Vec3d& position, float yawDegrees)
    {
        EntityBuildPackage package;
        const PackageEntityId entity = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { id }));
        EXPECT_TRUE(package.SetPersistentId(entity, id));
        const Transform3f pose{ position, Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees)), Vec3d::One() };
        EXPECT_TRUE(package.AddComponent<LocalTransform>(entity, LocalTransform{ pose }));
        EXPECT_TRUE(package.AddComponent<LinkAperture>(entity, LinkAperture{ Vec2d{ 1.0f, 2.0f } }));
        return package;
    }

    void AddFloor(PhysicsWorld& physics, const Vec3d& centre)
    {
        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(4.0f, 0.5f, 4.0f));
        floor.Position = centre - Vec3d(0.0f, 0.5f, 0.0f);
        floor.Motion = BodyMotion::Static;
        floor.Layer = CollisionLayer::Static;
        (void)physics.AddBody(floor);
    }

    struct WarningLines final : ILogSink
    {
        void Write(LogLevel level, std::string_view, std::string_view message) override
        {
            if (level == LogLevel::Warning)
                Lines.emplace_back(message);
        }

        std::vector<std::string> Lines;
    };

    LinkTraversalSystem::Services TraversalServices(CharacterMoverPool& movers, PhysicsWorld& physics, Logger& log)
    {
        LinkTraversalSystem::Services services;
        services.Movers = &movers;
        services.Physics = &physics;
        services.Log = &log;
        return services;
    }

    // The room's door faces -Z at the origin; the hall's faces -X at x = 40.
    struct BulkWorld
    {
        explicit BulkWorld(bool hallFloor)
            : Schema(EngineSchema())
            , Runtime(Schema)
            , Movers(Physics)
            , Warnings(Logging.AddSink<WarningLines>())
            , Traversal(Runtime, TraversalServices(Movers, Physics, Logging.GetLogger<LinkTraversalSystem>()))
        {
            World& world = Runtime.Entities();
            InstallMovementVocabulary(world);
            InstallPhysicsBackendRelocation(world, Physics, Movers);
            world.AddResource<ResolvedLinks>();
            RegisterEngineZoneRules(world);
            AddFloor(Physics, Vec3d::Zero());
            if (hallFloor)
                AddFloor(Physics, Vec3d(36.0f, 0.0f, 0.0f));
            Import(kRoom, ApertureAt(kRoomAperture, Vec3d{ 0, 1, 0 }, 0.0f));
            Import(kHall, ApertureAt(kHallAperture, Vec3d{ 40, 1, 0 }, 90.0f));
            EntityBuildPackage links;
            WorldLink door;
            door.Id = kDoor;
            door.ZoneA = kRoom;
            door.ZoneB = kHall;
            door.EndpointA.Target = kRoomAperture;
            door.EndpointB.Target = kHallAperture;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), door));
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(world, Schema, links, PersistentStoragePartition, ZoneStateScope{},
                                                   &error));
            world.GetResource<ResolvedLinks>().Update(Runtime);
            Partitions.Add(PersistentStoragePartition);
            Partitions.Add(PartitionOf(kRoom));
            Partitions.Add(PartitionOf(kHall));
        }

        void Import(ZoneId zone, const EntityBuildPackage& package)
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, package, kPlayed, &error)) << error.Message;
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
        }

        StoragePartitionId PartitionOf(ZoneId zone) { return Runtime.FindZone(zone)->Partition; }

        // A second link whose end stands `ahead` metres in front of the hall's door, facing it.
        void AddWindowFacingTheHallDoor(float ahead)
        {
            Import(kAlcove, ApertureAt(kAlcoveAperture, Vec3d{ 40.0f - ahead, 1, 0 }, -90.0f));
            Import(kAnnex, ApertureAt(kAnnexAperture, Vec3d{ 80, 1, 0 }, 0.0f));
            EntityBuildPackage links;
            WorldLink window;
            window.Id = kWindow;
            window.ZoneA = kAlcove;
            window.ZoneB = kAnnex;
            window.EndpointA.Target = kAlcoveAperture;
            window.EndpointB.Target = kAnnexAperture;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), window));
            World& world = Runtime.Entities();
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(world, Schema, links, PersistentStoragePartition, ZoneStateScope{},
                                                   &error));
            world.GetResource<ResolvedLinks>().Update(Runtime);
            Partitions.Add(PartitionOf(kAlcove));
            Partitions.Add(PartitionOf(kAnnex));
        }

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

        // One bulk physics tick: the request, the sweep, then the crossing judged after it.
        void Tick(EntityId character, const Vec3d& velocity)
        {
            World& world = Runtime.Entities();
            Movers.Reconcile(world, Partitions);
            if (MotionRequest* request = world.TryGet<MotionRequest>(character))
            {
                request->Velocity = velocity;
                request->UpAxis = Vec3d::Up();
            }
            Movers.Drive(world, Partitions, kDt, kGravity);
            Traversal.CrossRecordedSweeps();
            Traversal.Drain();
            Traversal.RescueStranded();
        }

        // Walks in the direction it is facing, carried through the door when it crosses.
        void WalkForward(EntityId character, int ticks)
        {
            for (int tick = 0; tick < ticks; ++tick)
            {
                const Vec3d forward = RelocationSerialOf(Runtime.Entities(), character) == 0
                    ? Vec3d(0.0f, 0.0f, 3.0f)
                    : Vec3d(-3.0f, 0.0f, 0.0f);
                Tick(character, forward + Vec3d(0.0f, -2.0f, 0.0f));
            }
        }

        Vec3d Centre(EntityId character)
        {
            return std::as_const(Runtime.Entities()).TryGet<LocalTransform>(character)->Value.Position;
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
        PhysicsWorld Physics;
        CharacterMoverPool Movers;
        LoggingProvider Logging;
        WarningLines& Warnings;
        LinkTraversalSystem Traversal;
        StoragePartitionSet Partitions;
    };
}

TEST(LinkTraversalBulkPass, SweepsAreRecordedOnlyWhenAsked)
{
    BulkWorld fx(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.Tick(walker, Vec3d(0.0f, 0.0f, 3.0f));
    EXPECT_TRUE(fx.Movers.RecordedSweeps().empty());
    fx.Movers.RecordSweeps(true);
    fx.Movers.Reconcile(fx.Runtime.Entities(), fx.Partitions);
    fx.Movers.Drive(fx.Runtime.Entities(), fx.Partitions, kDt, kGravity);
    ASSERT_EQ(fx.Movers.RecordedSweeps().size(), 1u);
    EXPECT_EQ(fx.Movers.RecordedSweeps()[0].Entity, walker);
}

TEST(LinkTraversalBulkPass, ACharacterSweptInBulkCrossesAndStandsOnTheFarFloor)
{
    BulkWorld fx(true);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);

    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
    EXPECT_LT(fx.Centre(walker).X, 39.0f) << "walked on out of the hall's door";
    EXPECT_NEAR(fx.Centre(walker).Z, 0.0f, 0.05f);
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::Stable)
        << "support is found again on arrival";
    EXPECT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear);
    EXPECT_TRUE(fx.Traversal.Straddlers().empty());
}

TEST(LinkTraversalBulkPass, ExitingOverEmptySpaceFalls)
{
    BulkWorld fx(false);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);
    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::None);
    EXPECT_LT(fx.Centre(walker).Y, 0.0f);
}

TEST(LinkTraversalBulkPass, AZoneOwnedCharacterKeepsItsIdAndMoverInTheFarZone)
{
    BulkWorld fx(true);
    fx.Movers.RecordSweeps(true);
    const EntityId visitor = fx.Character(Vec3d{ 0, 1.0f, -2 }, fx.PartitionOf(kRoom));
    fx.Runtime.Entities().AddComponent<CrossesZones>(visitor);
    fx.Tick(visitor, Vec3d(0.0f, -2.0f, 0.0f));
    const CharacterMoverLink before = *fx.Runtime.Entities().TryGet<CharacterMoverLink>(visitor);
    fx.WalkForward(visitor, 120);

    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), visitor), 1u);
    EXPECT_EQ(fx.Runtime.Entities().GetEntityPartition(visitor), fx.PartitionOf(kHall));
    const CharacterMoverLink* after = fx.Runtime.Entities().TryGet<CharacterMoverLink>(visitor);
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(after->MoverSlot, before.MoverSlot) << "moved between two active zones, the mover is kept";
    EXPECT_EQ(fx.Movers.MoverCount(), 1u);
}

// A box stands where the hall's door lets out. Pushing into the room's door
// holds the character on the room's side, logged once; moving the box lets the
// same push through.
TEST(LinkTraversalBulkPass, AnExitWithNoRoomForTheCapsuleHoldsItOnItsOwnSide)
{
    BulkWorld fx(true);
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.4f, 1.0f, 1.0f));
    box.Position = Vec3d(39.4f, 1.0f, 0.0f);
    box.Motion = BodyMotion::Static;
    box.Layer = CollisionLayer::Static;
    const PhysicsBodyId blocking = fx.Physics.AddBody(box);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);

    const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    EXPECT_GT(stats.Refusals[static_cast<std::size_t>(CrossingRefusal::ExitBlocked)], 1u);
    EXPECT_LT(fx.Centre(walker).Z, 0.0f) << "held in front of the room's door";
    const LinkCrossing& crossing = *fx.Runtime.Entities().TryGet<LinkCrossing>(walker);
    EXPECT_EQ(crossing.Phase, CrossingPhase::Overlapping);
    EXPECT_EQ(crossing.Refusal, CrossingRefusal::ExitBlocked);
    ASSERT_EQ(fx.Warnings.Lines.size(), 1u);
    EXPECT_NE(fx.Warnings.Lines[0].find("would not have room where it comes out of aperture B"), std::string::npos)
        << fx.Warnings.Lines[0];

    fx.Physics.RemoveBody(blocking);
    fx.WalkForward(walker, 30);
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
}

// The remainder of a fast crossing reaches a second aperture just past the hall's
// door and stops in front of it; the room check asks about that pose, not the one
// the full remainder would have reached.
TEST(LinkTraversalBulkPass, AnExitBlockedOnlyWhereASecondApertureStopsTheCharacterHoldsIt)
{
    BulkWorld fx(true);
    fx.AddWindowFacingTheHallDoor(0.3f);
    ASSERT_NE(fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kWindow), nullptr);
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.05f, 0.5f, 1.0f));
    box.Position = Vec3d(39.85f, 1.0f, 0.0f);
    box.Motion = BodyMotion::Static;
    box.Layer = CollisionLayer::Static;
    (void)fx.Physics.AddBody(box);
    fx.Movers.RecordSweeps(true);
    const EntityId runner = fx.Character(Vec3d{ 0, 1.0f, -0.5f }, PersistentStoragePartition);

    fx.Tick(runner, Vec3d(0.0f, 0.0f, 60.0f));

    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), runner), 0u);
    const LinkCrossing& crossing = *fx.Runtime.Entities().TryGet<LinkCrossing>(runner);
    EXPECT_EQ(crossing.Refusal, CrossingRefusal::ExitBlocked);
}

// Off to the side of the room's door, past the rectangle the capsule fits, with
// no rim to stop it: the centre walks behind the plane and stops there. After
// StrandedTicks it is put back out in front, once, and that is logged.
TEST(LinkTraversalBulkPass, ACharacterStandingBehindThePlaneInTheRimBandIsMovedOutInFront)
{
    BulkWorld fx(true);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0.85f, 1.0f, -0.4f }, PersistentStoragePartition);
    int walked = 0;
    while (fx.Centre(walker).Z <= 0.01f && walked++ < 60)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 1.0f));
    ASSERT_GT(fx.Centre(walker).Z, 0.01f);
    ASSERT_EQ(fx.Traversal.Straddlers().size(), 1u);
    const int behind = fx.Traversal.Straddlers()[0].TicksBehind;
    ASSERT_GE(behind, 1);
    const LinkCrossing& crossing = *fx.Runtime.Entities().TryGet<LinkCrossing>(walker);
    ASSERT_EQ(crossing.Phase, CrossingPhase::Overlapping);
    ASSERT_EQ(crossing.Refusal, CrossingRefusal::None);
    const Vec3d stopped = fx.Centre(walker);

    const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
    for (int tick = behind + 1; tick < LinkTraversalSystem::StrandedTicks; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    EXPECT_EQ(stats.Rescues, 0u);
    EXPECT_GT(fx.Centre(walker).Z, 0.0f);

    fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    EXPECT_EQ(stats.Rescues, 1u);
    EXPECT_LT(fx.Centre(walker).Z, 0.0f) << "put in front of the plane";
    EXPECT_NEAR(fx.Centre(walker).X, stopped.X, 1e-3f) << "straight out, where there is room";
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    const auto rescued = [&] {
        return std::ranges::count_if(fx.Warnings.Lines, [](const std::string& line) {
            return line.find("rim band") != std::string::npos && line.find("moved out in front") != std::string::npos;
        });
    };
    EXPECT_EQ(rescued(), 1);

    for (int tick = 0; tick < 2 * LinkTraversalSystem::StrandedTicks; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    EXPECT_EQ(stats.Rescues, 1u) << "in front of the plane it is not stranded";
    EXPECT_EQ(rescued(), 1);
}

TEST(LinkTraversalBulkPass, ARecessTooShallowForTheCharacterIsReportedOncePerAperture)
{
    for (const auto& [wallDepth, reported] : { std::pair{ 0.2f, 1u }, std::pair{ 1.0f, 0u } })
    {
        BulkWorld fx(true);
        BodyDesc wall;
        wall.Shape = CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 0.1f));
        wall.Position = Vec3d(0.0f, 1.0f, wallDepth + 0.1f);
        wall.Motion = BodyMotion::Static;
        wall.Layer = CollisionLayer::Static;
        (void)fx.Physics.AddBody(wall);
        fx.Movers.RecordSweeps(true);

        const EntityId first = fx.Character(Vec3d{ 0, 1.0f, -0.25f }, PersistentStoragePartition);
        fx.Tick(first, Vec3d(0.0f, -2.0f, 0.0f));
        const EntityId second = fx.Character(Vec3d{ 0.2f, 1.0f, -0.25f }, PersistentStoragePartition);
        fx.Tick(second, Vec3d(0.0f, -2.0f, 0.0f));

        ASSERT_EQ(fx.Traversal.Straddlers().size(), 2u) << "both reach the plane";
        EXPECT_EQ(EnsureLinkCrossings(fx.Runtime.Entities()).Stats.RecessTooShallow, reported) << wallDepth;
    }
}

// An opening exactly the aperture's size, its sides and top flush with the
// rectangle's edges and running back a deep recess, is no shallow recess for a
// character touching it off to one side or in the air.
TEST(LinkTraversalBulkPass, AnOpeningFlushWithTheApertureIsNotReportedShallow)
{
    for (const Vec3d& touching : { Vec3d{ 0.75f, 1.0f, -0.25f }, Vec3d{ -0.75f, 1.0f, -0.25f },
                                   Vec3d{ 0.0f, 2.2f, -0.25f } })
    {
        BulkWorld fx(true);
        const auto wall = [&](const Vec3d& halfExtents, const Vec3d& centre) {
            BodyDesc body;
            body.Shape = CollisionShape::MakeBox(halfExtents);
            body.Position = centre;
            body.Motion = BodyMotion::Static;
            body.Layer = CollisionLayer::Static;
            (void)fx.Physics.AddBody(body);
        };
        // The room's aperture spans x -1..1, y -1..3 at z 0; its recess runs 1.5 m back.
        wall(Vec3d(0.25f, 2.0f, 0.75f), Vec3d(-1.25f, 1.0f, 0.75f));
        wall(Vec3d(0.25f, 2.0f, 0.75f), Vec3d(1.25f, 1.0f, 0.75f));
        wall(Vec3d(1.0f, 0.25f, 0.75f), Vec3d(0.0f, 3.25f, 0.75f));
        fx.Movers.RecordSweeps(true);

        const EntityId character = fx.Character(touching, PersistentStoragePartition);
        fx.Tick(character, Vec3d(0.0f, -2.0f, 0.0f));

        ASSERT_EQ(fx.Traversal.Straddlers().size(), 1u) << touching.X << ", " << touching.Y;
        EXPECT_EQ(EnsureLinkCrossings(fx.Runtime.Entities()).Stats.RecessTooShallow, 0u)
            << touching.X << ", " << touching.Y;
    }
}

TEST(LinkTraversalBulkPass, TheBulkPassAndTheSharedStepCrossOnTheSameTickAtTheSamePlace)
{
    // The step a replay runs and the live bulk pass, given the same request every tick.
    BulkWorld stepped(true);
    BulkWorld bulk(true);
    bulk.Movers.RecordSweeps(true);
    const EntityId replayed = stepped.Character(Vec3d{ 0.1f, 1.0f, -2 }, PersistentStoragePartition);
    const EntityId live = bulk.Character(Vec3d{ 0.1f, 1.0f, -2 }, PersistentStoragePartition);
    MovementIntent intent;
    intent.WishDir = Vec3d{ 0, 0, 1 };
    int steppedTick = -1;
    int bulkTick = -1;
    for (int tick = 0; tick < 240; ++tick)
    {
        World& one = stepped.Runtime.Entities();
        World& two = bulk.Runtime.Entities();
        stepped.Movers.Reconcile(one, stepped.Partitions);
        bulk.Movers.Reconcile(two, bulk.Partitions);
        const std::uint32_t serialBefore = RelocationSerialOf(one, replayed);
        StepCharacterTick(one, &stepped.Movers, replayed, intent, static_cast<std::uint64_t>(tick), kDt, kGravity,
                          Vec3d::Up());
        // The request the sweep ran with: a crossing turned the stored one through the link afterwards.
        MotionRequest request = *std::as_const(one).TryGet<MotionRequest>(replayed);
        if (RelocationSerialOf(one, replayed) != serialBefore)
        {
            const Quatf back = one.GetResource<ResolvedLinks>().Find(kDoor)->BToA.Rotation;
            request.Velocity = back.RotateVector(request.Velocity);
            request.UpAxis = back.RotateVector(request.UpAxis);
        }
        *two.TryGet<MotionRequest>(live) = request;
        bulk.Movers.Drive(two, bulk.Partitions, kDt, kGravity);
        bulk.Traversal.CrossRecordedSweeps();
        bulk.Traversal.Drain();
        if (steppedTick < 0 && RelocationSerialOf(one, replayed) == 1u)
            steppedTick = tick;
        if (bulkTick < 0 && RelocationSerialOf(two, live) == 1u)
            bulkTick = tick;
        ASSERT_LT((stepped.Centre(replayed) - bulk.Centre(live)).Magnitude(), 1e-4f) << "tick " << tick;
    }
    ASSERT_GE(steppedTick, 0) << "the walk reached the door";
    EXPECT_EQ(steppedTick, bulkTick);
}
