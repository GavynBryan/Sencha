#include <abilities/AbilityKit.h>
#include <camera/CameraClearance.h>
#include <controller/LookOrientation.h>
#include <ecs/WorldComponentSchema.h>
#include <line/ContactLine.h>
#include <logic/decision/DecisionAgent.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/HeldMotion.h>
#include <navigation/NavAgent.h>
#include <navigation/NavAgentRequests.h>
#include <perception/ObservationMemory.h>
#include <physics/SensorOverlaps.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileState.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationRules.h>
#include <world/relocation/RelocationSerial.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

// A component a game might add, for the rules a later component brings with it.
struct TestAnchor
{
    Vec3d Point = Vec3d::Zero();
};
SENCHA_DECLARE_COMPONENT_TYPE(TestAnchor, "test.relocation.anchor");

namespace
{
    constexpr StoragePartitionId kHere{ 5 };
    constexpr float kQuarter = std::numbers::pi_v<float> * 0.5f;
    const Quatf kQuarterTurn = Quatf::FromAxisAngle(Vec3d::Up(), kQuarter);
    const Transform3f kMapping{ Vec3d(100.0f, 0.0f, -20.0f), kQuarterTurn, Vec3d::One() };

    bool Near(const Vec3d& a, const Vec3d& b) { return (a - b).Magnitude() < 1e-4f; }

    void MapAnchor(TestAnchor& anchor, const RelocationFrame& frame)
    {
        anchor.Point = frame.MapPoint(anchor.Point);
    }

    WorldComponentSchema EngineSchema()
    {
        WorldComponentSchema schema;
        ComponentRegistrar registrar(&schema, nullptr, nullptr);
        RegisterEngineComponents(registrar);
        registrar.Add<TestAnchor>();
        schema.Seal();
        return schema;
    }

    struct RelocationWorld
    {
        RelocationWorld()
            : Schema(EngineSchema())
            , Runtime(Schema)
        {
            InstallMovementVocabulary(Entities());
        }

        World& Entities() { return Runtime.Entities(); }

        EntityId Spawn(const Vec3d& position, StoragePartitionId partition = kHere)
        {
            World& world = Entities();
            const Transform3f pose{ position, Quatf::Identity(), Vec3d::One() };
            const EntityId entity = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            return entity;
        }

        EntityId SpawnChild(EntityId parent, const Vec3d& offset)
        {
            World& world = Entities();
            const Transform3f local{ offset, Quatf::Identity(), Vec3d::One() };
            const Transform3f placed = world.TryGet<WorldTransform>(parent)->Value * local;
            const EntityId child = world.CreateEntity(world.GetEntityPartition(parent));
            world.AddComponent<LocalTransform>(child, LocalTransform{ local });
            world.AddComponent<WorldTransform>(child, WorldTransform{ placed });
            world.AddComponent<Parent>(child, Parent{ parent });
            return child;
        }

        RelocationResult Relocate(EntityId root, const Transform3f& mapping = kMapping)
        {
            return RelocateEntity(Entities(), root, RigidRelocation{ .Mapping = mapping });
        }

        template <typename T>
        const T& Read(EntityId entity)
        {
            return *std::as_const(Entities()).TryGet<T>(entity);
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
    };
}

TEST(Relocation, EveryEngineEntryRelocatesTheStateItOwns)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId mover = fx.Spawn(Vec3d(1.0f, 0.0f, 2.0f));
    const Vec3d east(1.0f, 0.0f, 0.0f);
    const Vec3d turned = kQuarterTurn.RotateVector(east);
    world.AddComponent<KinematicState>(mover, KinematicState{ .Velocity = east });
    world.AddComponent<MovementIntent>(mover, MovementIntent{ .WishDir = east });
    MotionBursts bursts;
    bursts.Slots[0].Owner = LeaseOwner{ mover, 1 };
    bursts.Slots[0].Velocity = east;
    world.AddComponent<MotionBursts>(mover, bursts);
    world.AddComponent<MotionImpulse>(mover, MotionImpulse{ .DeltaVelocity = east });
    world.AddComponent<MotionAxisOverride>(mover, MotionAxisOverride{ .PlanarVelocity = east });
    world.AddComponent<LocomotionOutput>(mover, LocomotionOutput{ .Velocity = east, .UpAxis = Vec3d::Up() });
    world.AddComponent<MotionRequest>(mover, MotionRequest{ .Velocity = east, .UpAxis = Vec3d::Up() });
    SupportState support;
    support.Normal = east;
    support.Kind = SupportKind::Stable;
    world.AddComponent<SupportState>(mover, support);
    Immersion immersion;
    immersion.Volume = mover;
    immersion.Fraction = 0.5f;
    world.AddComponent<Immersion>(mover, immersion);
    world.AddComponent<CameraClearance>(mover, CameraClearance{ .Boundary = Plane(east, 0.0f), .Held = true });
    TetherSession tether;
    tether.Active.Owner = LeaseOwner{ mover, 2 };
    tether.Active.Point = east;
    tether.Active.Length = 3.0f;
    world.AddComponent<TetherSession>(mover, tether);
    RigidBody body;
    body.LinearVelocity = east;
    body.AngularVelocity = east;
    world.AddComponent<RigidBody>(mover, body);
    world.AddComponent<ProjectileMotion>(mover, ProjectileMotion{ .Velocity = east });
    world.AddComponent<LookOrientation>(mover, LookOrientation{ .Yaw = 0.25f });
    ObservationMemory memory;
    memory.Count = 1;
    memory.Entries[0].Position = east;
    world.AddComponent<ObservationMemory>(mover, memory);
    DecisionAgent agent;
    agent.Option = 3;
    agent.HasDestination = true;
    agent.Destination = east;
    world.AddComponent<DecisionAgent>(mover, agent);
    world.AddComponent<NavAgentRequest>(mover, NavAgentRequest{});
    world.AddComponent<NavAgentProgress>(mover, NavAgentProgress{});
    NavDestination destination;
    destination.Point = east;
    const NavRequestId first = RequestNavigation(world, mover, destination);
    ASSERT_TRUE(first.IsValid());

    const RelocationResult result = fx.Relocate(mover);

    ASSERT_EQ(result.Outcome, RelocationOutcome::Relocated);
    EXPECT_TRUE(Near(fx.Read<LocalTransform>(mover).Value.Position, kMapping.TransformPoint(Vec3d(1.0f, 0.0f, 2.0f))));
    EXPECT_TRUE(fx.Read<LocalTransform>(mover).Value.Rotation.NearlyEquals(kQuarterTurn, 1e-5f));
    EXPECT_TRUE(Near(fx.Read<WorldTransform>(mover).Value.Position, kMapping.TransformPoint(Vec3d(1.0f, 0.0f, 2.0f))));
    EXPECT_TRUE(Near(fx.Read<KinematicState>(mover).Velocity, turned));
    EXPECT_TRUE(Near(fx.Read<MovementIntent>(mover).WishDir, turned));
    EXPECT_TRUE(Near(fx.Read<MotionBursts>(mover).Slots[0].Velocity, turned));
    EXPECT_TRUE(Near(fx.Read<MotionImpulse>(mover).DeltaVelocity, turned));
    EXPECT_TRUE(Near(fx.Read<MotionAxisOverride>(mover).PlanarVelocity, turned));
    EXPECT_TRUE(Near(fx.Read<LocomotionOutput>(mover).Velocity, turned));
    EXPECT_TRUE(Near(fx.Read<LocomotionOutput>(mover).UpAxis, Vec3d::Up()));
    EXPECT_TRUE(Near(fx.Read<MotionRequest>(mover).Velocity, turned));
    EXPECT_EQ(fx.Read<SupportState>(mover).Kind, SupportKind::None) << "support is found again on the far side";
    EXPECT_FALSE(fx.Read<Immersion>(mover).Volume.IsValid());
    EXPECT_FALSE(fx.Read<CameraClearance>(mover).Held);
    EXPECT_TRUE(fx.Read<TetherSession>(mover).Active.Owner.IsSet()) << "a tether is not cut by a relocation";
    EXPECT_TRUE(Near(fx.Read<TetherSession>(mover).Active.Point, kMapping.TransformPoint(east)))
        << "a tether to a point keeps its point where the mapping put it";
    EXPECT_TRUE(Near(fx.Read<RigidBody>(mover).LinearVelocity, turned));
    EXPECT_TRUE(Near(fx.Read<RigidBody>(mover).AngularVelocity, turned));
    EXPECT_TRUE(Near(fx.Read<ProjectileMotion>(mover).Velocity, turned));
    EXPECT_NEAR(fx.Read<LookOrientation>(mover).Yaw, 0.25f + kQuarter, 1e-5f);
    EXPECT_EQ(fx.Read<ObservationMemory>(mover).Count, 0u);
    EXPECT_FALSE(fx.Read<DecisionAgent>(mover).HasDestination);
    EXPECT_EQ(fx.Read<DecisionAgent>(mover).Option, 3u) << "only its places are forgotten";
    const NavAgentRequest& order = fx.Read<NavAgentRequest>(mover);
    EXPECT_NE(order.Id, first) << "the order is given again";
    EXPECT_TRUE(Near(order.Point, east)) << "a point order names a place in the world, which did not move";
}

TEST(Relocation, AnOrderThatIsOverIsNotGivenAgain)
{
    RelocationWorld fx;
    const EntityId walker = fx.Spawn(Vec3d::Zero());
    NavAgentRequest order;
    order.Kind = NavDestinationKind::Point;
    order.Ended = true;
    fx.Entities().AddComponent<NavAgentRequest>(walker, order);
    fx.Entities().AddComponent<NavAgentProgress>(walker, NavAgentProgress{});
    const NavRequestId given = fx.Read<NavAgentRequest>(walker).Id;
    ASSERT_EQ(fx.Relocate(walker).Outcome, RelocationOutcome::Relocated);
    EXPECT_EQ(fx.Read<NavAgentRequest>(walker).Id, given);
}

TEST(Relocation, TheTurnedYawFacesTheWayTheMappingTurnsTheBody)
{
    RelocationWorld fx;
    const EntityId turret = fx.Spawn(Vec3d::Zero());
    fx.Entities().AddComponent<LookOrientation>(turret, LookOrientation{ .Yaw = 0.4f });
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), -2.5f);

    ASSERT_EQ(fx.Relocate(turret, Transform3f{ Vec3d::Zero(), turn, Vec3d::One() }).Outcome,
              RelocationOutcome::Relocated);

    const Vec3d expected = (turn * Quatf::FromAxisAngle(Vec3d::Up(), 0.4f)).RotateVector(Vec3d::Forward());
    const Vec3d facing =
        Quatf::FromAxisAngle(Vec3d::Up(), fx.Read<LookOrientation>(turret).Yaw).RotateVector(Vec3d::Forward());
    EXPECT_TRUE(Near(facing, expected));
}

TEST(Relocation, AMappingThatTiltsUpTurnsTheAimAndTipsABodyThatTumbles)
{
    RelocationWorld fx;
    const EntityId turret = fx.Spawn(Vec3d::Zero());
    fx.Entities().AddComponent<LookOrientation>(turret, LookOrientation{ .Yaw = 0.4f });
    fx.Entities().AddComponent<KinematicState>(turret, KinematicState{ .Velocity = Vec3d::Up() });
    const Quatf tilt = Quatf::FromAxisAngle(Vec3d::Right(), 1.0f);

    const RelocationResult result = fx.Relocate(turret, Transform3f{ Vec3d::Zero(), tilt, Vec3d::One() });

    ASSERT_EQ(result.Outcome, RelocationOutcome::Relocated);
    const LookOrientation& look = fx.Read<LookOrientation>(turret);
    const Vec3d before = Quatf::FromPitchYawRoll(0.0f, 0.4f, 0.0f).RotateVector(Vec3d::Forward());
    EXPECT_TRUE(Near(Quatf::FromPitchYawRoll(look.Pitch, look.Yaw, 0.0f).RotateVector(Vec3d::Forward()),
                     tilt.RotateVector(before)));
    EXPECT_TRUE(Near(fx.Read<KinematicState>(turret).Velocity, tilt.RotateVector(Vec3d::Up())));
    EXPECT_EQ(fx.Read<LocalTransform>(turret).Value.Rotation, tilt * Quatf::Identity()) << "it asked for no upright mapping";
}

// What a character asks for: its poses by the upright mapping, its motion by the link's.
TEST(Relocation, AnUprightTravellersPosesGoThroughItsOwnMappingAndItsMotionThroughTheLinks)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const Vec3d centre(3.0f, 1.0f, 2.0f);
    const EntityId walker = fx.Spawn(centre);
    const EntityId held = fx.SpawnChild(walker, Vec3d(0.5f, 0.6f, -0.4f));
    const Vec3d east(1.0f, 0.0f, 0.0f);
    world.AddComponent<KinematicState>(walker, KinematicState{ .Velocity = Vec3d(0.0f, -20.0f, 1.0f) });
    world.AddComponent<MotionImpulse>(walker, MotionImpulse{ .DeltaVelocity = east });
    world.AddComponent<MovementIntent>(walker, MovementIntent{ .WishDir = east });
    world.AddComponent<LocomotionOutput>(walker, LocomotionOutput{ .Velocity = east, .UpAxis = Vec3d::Up() });
    world.AddComponent<MotionRequest>(walker, MotionRequest{ .Velocity = east, .UpAxis = Vec3d::Up() });

    const Transform3f mapping{ Vec3d(50.0f, 4.0f, 0.0f), Quatf::FromAxisAngle(Vec3d::Right(), kQuarter), Vec3d::One() };
    const float yaw = 0.8f;
    const Vec3d stoodUp(0.0f, 0.5f, 0.1f);
    Transform3f upright = PoseMappingAbout(mapping, centre, yaw, Vec3d::Up());
    upright.Position += stoodUp;
    const RelocationResult result =
        RelocateEntity(world, walker, RigidRelocation{ .Mapping = mapping, .PoseMapping = upright });
    ASSERT_EQ(result.Outcome, RelocationOutcome::Relocated);

    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), yaw);
    const Vec3d landed = mapping.TransformPoint(centre) + stoodUp;
    EXPECT_TRUE(Near(fx.Read<LocalTransform>(walker).Value.Position, landed));
    EXPECT_TRUE(fx.Read<LocalTransform>(walker).Value.Rotation.NearlyEquals(turn, 1e-5f));
    EXPECT_TRUE(Near(fx.Read<WorldTransform>(held).Value.Position, landed + turn.RotateVector(Vec3d(0.5f, 0.6f, -0.4f))))
        << "what it carries stands up with it";
    EXPECT_TRUE(Near(fx.Read<KinematicState>(walker).Velocity, mapping.Rotation.RotateVector(Vec3d(0.0f, -20.0f, 1.0f))));
    EXPECT_TRUE(Near(fx.Read<MotionImpulse>(walker).DeltaVelocity, mapping.Rotation.RotateVector(east)));
    EXPECT_TRUE(Near(fx.Read<MovementIntent>(walker).WishDir, turn.RotateVector(east))) << "the way it faces, held level";
    EXPECT_TRUE(Near(fx.Read<LocomotionOutput>(walker).UpAxis, Vec3d::Up()));
    EXPECT_TRUE(Near(fx.Read<MotionRequest>(walker).UpAxis, Vec3d::Up()));

    const std::span<const FrameRelocation> record = world.GetResource<FrameRelocations>().All();
    ASSERT_EQ(record.size(), 2u);
    EXPECT_EQ(record[0].Mapping, mapping) << "the whole turn, for a view that rolls upright after it";
    EXPECT_TRUE(Near(record[0].Before.Position, centre));
    EXPECT_TRUE(Near(record[1].Before.Position, centre + Vec3d(0.5f, 0.6f, -0.4f)));
    EXPECT_EQ(record[0].Serial, 1u);
}

TEST(Relocation, ATetherToAnEntityKeepsNamingItWhetherOrNotItMovedToo)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId hook = fx.Spawn(Vec3d(5.0f, 0.0f, 0.0f));
    const EntityId hauler = fx.Spawn(Vec3d::Zero());
    const EntityId hauled = fx.SpawnChild(hauler, Vec3d(1.0f, 0.0f, 0.0f));
    TetherSession tether;
    tether.Active.Owner = LeaseOwner{ hook, 1 };
    tether.Active.Point = Vec3d(9.0f, 9.0f, 9.0f);
    tether.Active.Length = 2.0f;
    tether.Active.Anchor = hauler;
    world.AddComponent<TetherSession>(hauled, tether);
    tether.Active.Anchor = hook;
    world.AddComponent<TetherSession>(hauler, tether);

    ASSERT_EQ(fx.Relocate(hauler).Outcome, RelocationOutcome::Relocated);

    EXPECT_EQ(fx.Read<TetherSession>(hauled).Active.Anchor, hauler) << "an anchor carried along stays valid";
    EXPECT_EQ(fx.Read<TetherSession>(hauler).Active.Anchor, hook) << "an anchor left behind is the caller's question";
    EXPECT_TRUE(fx.Read<TetherSession>(hauler).Active.Owner.IsSet());
    EXPECT_TRUE(Near(fx.Read<TetherSession>(hauled).Active.Point, Vec3d(9.0f, 9.0f, 9.0f)))
        << "the point of a tether to an entity means nothing and is left alone";
}

TEST(Relocation, AClingToASurfaceLeftBehindLeavesTheModeThroughItsOwnRequest)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId wall = fx.Spawn(Vec3d(0.0f, 0.0f, -1.0f));
    const EntityId climber = fx.Spawn(Vec3d::Zero());
    world.AddComponent<ModeTransitionRequest>(climber, ModeTransitionRequest{});
    ClingSession cling;
    cling.Surface = wall;
    cling.Anchor = Vec3d(1.0f, 2.0f, 3.0f);
    world.AddComponent<ClingSession>(climber, cling);

    ASSERT_EQ(fx.Relocate(climber).Outcome, RelocationOutcome::Relocated);

    const ModeTransitionRequest& request = fx.Read<ModeTransitionRequest>(climber);
    EXPECT_TRUE(request.Pending);
    EXPECT_EQ(request.Class, ModeRequestClass::Forced);
    EXPECT_EQ(request.Target, world.GetResource<LocomotionModeRegistry>().FreeMode());
}

TEST(Relocation, AClingToASurfaceThatMovedTooIsCarriedAndKept)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId raft = fx.Spawn(Vec3d::Zero());
    const EntityId climber = fx.SpawnChild(raft, Vec3d(0.0f, 1.0f, 0.0f));
    world.AddComponent<ModeTransitionRequest>(climber, ModeTransitionRequest{});
    ClingSession cling;
    cling.Surface = raft;
    cling.Anchor = Vec3d(1.0f, 2.0f, 3.0f);
    cling.SurfaceNormal = Vec3d(1.0f, 0.0f, 0.0f);
    world.AddComponent<ClingSession>(climber, cling);

    ASSERT_EQ(fx.Relocate(raft).Outcome, RelocationOutcome::Relocated);

    EXPECT_FALSE(fx.Read<ModeTransitionRequest>(climber).Pending);
    EXPECT_TRUE(Near(fx.Read<ClingSession>(climber).Anchor, kMapping.TransformPoint(Vec3d(1.0f, 2.0f, 3.0f))));
    EXPECT_TRUE(Near(fx.Read<ClingSession>(climber).SurfaceNormal, kQuarterTurn.RotateVector(Vec3d(1.0f, 0.0f, 0.0f))));
}

TEST(Relocation, ALineOutFromARelocatedInstigatorDrawsHome)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId caster = fx.Spawn(Vec3d::Zero());
    const EntityId elsewhere = fx.Spawn(Vec3d::Zero());
    const EntityId line = fx.Spawn(Vec3d(10.0f, 0.0f, 0.0f));
    const EntityId other = fx.Spawn(Vec3d(10.0f, 0.0f, 0.0f));
    ContactLineState state;
    state.Instigator = caster;
    state.Stage = ContactLineStage::Anchored;
    state.Kept = true;
    state.Tip = Vec3d(10.0f, 0.0f, 0.0f);
    world.AddComponent<ContactLineState>(line, state);
    state.Instigator = elsewhere;
    world.AddComponent<ContactLineState>(other, state);
    WorldTransformHistory steady;
    steady.State = HistoryState::Steady;
    world.AddComponent<WorldTransformHistory>(line, steady);

    ASSERT_EQ(fx.Relocate(caster).Outcome, RelocationOutcome::Relocated) << "a line does not hold a relocation back";

    EXPECT_EQ(fx.Read<ContactLineState>(line).Stage, ContactLineStage::Retracting);
    EXPECT_EQ(fx.Read<ContactLineState>(other).Stage, ContactLineStage::Anchored);

    // The tip draws home on the instigator's side, so the span never stretches across the mapping.
    const Vec3d carried = kMapping.TransformPoint(Vec3d(10.0f, 0.0f, 0.0f));
    EXPECT_TRUE(Near(fx.Read<ContactLineState>(line).Tip, carried));
    EXPECT_TRUE(Near(fx.Read<LocalTransform>(line).Value.Position, carried));
    EXPECT_TRUE(Near(fx.Read<WorldTransform>(line).Value.Position, carried));
    EXPECT_EQ(fx.Read<WorldTransformHistory>(line).State, HistoryState::Carrying);
    EXPECT_TRUE(Near(fx.Read<ContactLineState>(other).Tip, Vec3d(10.0f, 0.0f, 0.0f)));
    EXPECT_TRUE(Near(fx.Read<LocalTransform>(other).Value.Position, Vec3d(10.0f, 0.0f, 0.0f)));
}

TEST(Relocation, AComponentWhoseRuleRefusesStopsTheWholeGroupByNameAndChangesNothing)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId root = fx.Spawn(Vec3d(1.0f, 0.0f, 0.0f));
    const EntityId marker = fx.SpawnChild(root, Vec3d(0.0f, 1.0f, 0.0f));
    world.AddComponent<TestAnchor>(marker, TestAnchor{});
    world.AddComponent<KinematicState>(root, KinematicState{ .Velocity = Vec3d(1.0f, 0.0f, 0.0f) });
    RefuseRelocation<TestAnchor>(world);

    const RelocationResult result = fx.Relocate(root);

    EXPECT_EQ(result.Outcome, RelocationOutcome::Refused);
    EXPECT_EQ(result.Component, "test.relocation.anchor");
    EXPECT_TRUE(Near(fx.Read<LocalTransform>(root).Value.Position, Vec3d(1.0f, 0.0f, 0.0f)));
    EXPECT_TRUE(Near(fx.Read<KinematicState>(root).Velocity, Vec3d(1.0f, 0.0f, 0.0f)));
    EXPECT_EQ(world.GetEntityPartition(root), kHere);
    EXPECT_EQ(RelocationSerialOf(world, root), 0u);
}

TEST(Relocation, ALaterComponentAddsItsOwnRuleOrRefusal)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId marker = fx.Spawn(Vec3d::Zero());
    world.AddComponent<TestAnchor>(marker, TestAnchor{ .Point = Vec3d(0.0f, 0.0f, -1.0f) });

    RefuseRelocation<TestAnchor>(world);
    EXPECT_EQ(fx.Relocate(marker).Component, "test.relocation.anchor");

    SetRelocationRule<TestAnchor>(world, RelocationRuleKind::Maps, &RelocateValue<TestAnchor, &MapAnchor>);
    ASSERT_EQ(fx.Relocate(marker).Outcome, RelocationOutcome::Relocated);
    EXPECT_TRUE(Near(fx.Read<TestAnchor>(marker).Point, kMapping.TransformPoint(Vec3d(0.0f, 0.0f, -1.0f))));
}

TEST(Relocation, WhatTheOperationCannotMapIsRefusedBeforeAnythingMoves)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId root = fx.Spawn(Vec3d::Zero());
    const EntityId child = fx.SpawnChild(root, Vec3d(0.0f, 1.0f, 0.0f));

    EXPECT_EQ(fx.Relocate(child).Outcome, RelocationOutcome::Parented);
    EXPECT_EQ(fx.Relocate(root, Transform3f{ Vec3d::Zero(), Quatf::Identity(), Vec3d(2.0f, 2.0f, 2.0f) }).Outcome,
              RelocationOutcome::NotRigid);
    world.DestroyEntity(child);
    EXPECT_EQ(fx.Relocate(child).Outcome, RelocationOutcome::Gone);
    EXPECT_EQ(world.GetEntityPartition(root), kHere);
    EXPECT_EQ(RelocationSerialOf(world, root), 0u);
}

TEST(Relocation, TheSerialAdvancesOncePerRelocationAndTheFrameRecordsEachMapping)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId root = fx.Spawn(Vec3d::Zero());
    const EntityId child = fx.SpawnChild(root, Vec3d(0.0f, 1.0f, 0.0f));
    EXPECT_EQ(RelocationSerialOf(world, root), 0u);

    EXPECT_EQ(fx.Relocate(root).Serial, 1u);
    const Transform3f back = InverseRigidMapping(kMapping);
    EXPECT_EQ(fx.Relocate(root, back).Serial, 2u);

    EXPECT_EQ(RelocationSerialOf(world, root), 2u);
    EXPECT_EQ(RelocationSerialOf(world, child), 2u) << "a child's world pose jumped with its root's";
    const std::span<const FrameRelocation> record = world.GetResource<FrameRelocations>().All();
    ASSERT_EQ(record.size(), 4u);
    EXPECT_EQ(record[0].Entity, root);
    EXPECT_EQ(record[0].Serial, 1u);
    EXPECT_TRUE(record[0].Mapping.NearlyEquals(kMapping, 1e-5f));
    EXPECT_EQ(record[1].Entity, child);
    EXPECT_EQ(record[2].Serial, 2u);
    EXPECT_TRUE(record[2].Mapping.NearlyEquals(back, 1e-5f));

    ClearFrameRelocations(world);
    EXPECT_TRUE(world.GetResource<FrameRelocations>().All().empty());
}

TEST(Relocation, ADescendantKeepsItsLocalPoseAndFollowsInWorldSpace)
{
    RelocationWorld fx;
    const EntityId root = fx.Spawn(Vec3d(2.0f, 0.0f, 0.0f));
    const EntityId child = fx.SpawnChild(root, Vec3d(0.0f, 1.0f, 0.0f));

    ASSERT_EQ(fx.Relocate(root).Outcome, RelocationOutcome::Relocated);

    EXPECT_TRUE(Near(fx.Read<LocalTransform>(child).Value.Position, Vec3d(0.0f, 1.0f, 0.0f)));
    EXPECT_TRUE(Near(fx.Read<WorldTransform>(child).Value.Position, kMapping.TransformPoint(Vec3d(2.0f, 1.0f, 0.0f))));
}

TEST(Relocation, TheSensorPairsOfWhatMovedAreKeptSoTheNextSampleExitsThem)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    SensorOverlaps& overlaps = world.AddResource<SensorOverlaps>();
    const EntityId sensor = fx.Spawn(Vec3d::Zero());
    const EntityId walker = fx.Spawn(Vec3d::Zero());
    const EntityId bystander = fx.Spawn(Vec3d::Zero());
    overlaps.Begin();
    (void)overlaps.Observe(SensorPair{ sensor, walker }, true);
    (void)overlaps.Observe(SensorPair{ sensor, bystander }, true);
    (void)overlaps.Commit(1);

    ASSERT_EQ(fx.Relocate(walker).Outcome, RelocationOutcome::Relocated);

    overlaps.Begin();
    (void)overlaps.Observe(SensorPair{ sensor, bystander }, true);
    (void)overlaps.Commit(2);
    for (const SensorOccurrence& occurrence : overlaps.Occurrences())
        EXPECT_EQ(occurrence.Transition,
                  occurrence.Pair.Activator == walker ? SensorTransition::Exit : SensorTransition::Stay);
    EXPECT_EQ(overlaps.Occurrences().size(), 2u);
}

TEST(Relocation, EveryMemberStaysInItsPartition)
{
    RelocationWorld fx;
    const EntityId root = fx.Spawn(Vec3d::Zero());
    const EntityId child = fx.SpawnChild(root, Vec3d(0.0f, 1.0f, 0.0f));

    ASSERT_EQ(fx.Relocate(root).Outcome, RelocationOutcome::Relocated);

    EXPECT_EQ(fx.Entities().GetEntityPartition(root), kHere);
    EXPECT_EQ(fx.Entities().GetEntityPartition(child), kHere);
}

TEST(Relocation, APlacementMovesTheGroupByOneOffsetAndRefusesAChild)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId root = fx.Spawn(Vec3d(1.0f, 0.0f, 0.0f));
    const EntityId child = fx.SpawnChild(root, Vec3d(0.0f, 1.0f, 0.0f));

    ASSERT_EQ(PlaceEntity(world, root, Vec3d(5.0f, 0.0f, 2.0f)), PlacementOutcome::Placed);

    EXPECT_TRUE(Near(fx.Read<LocalTransform>(root).Value.Position, Vec3d(5.0f, 0.0f, 2.0f)));
    EXPECT_TRUE(Near(fx.Read<WorldTransform>(root).Value.Position, Vec3d(5.0f, 0.0f, 2.0f)));
    EXPECT_TRUE(Near(fx.Read<WorldTransform>(child).Value.Position, Vec3d(5.0f, 1.0f, 2.0f)));
    EXPECT_TRUE(Near(fx.Read<LocalTransform>(child).Value.Position, Vec3d(0.0f, 1.0f, 0.0f)));
    EXPECT_EQ(PlaceEntity(world, child, Vec3d::Zero()), PlacementOutcome::Parented);
}

TEST(Relocation, APlacementLeavesWhichWayIsDownAndHowTheBodyStands)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId walker = fx.Spawn(Vec3d(1.0f, 0.0f, 0.0f));
    world.AddComponent<GravityFrame>(walker, GravityFrame{});
    ASSERT_TRUE(SetGravityAndTurnBody(world, walker, Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f)), { "test" }));
    const Quatf frame = fx.Read<GravityFrame>(walker).Rotation;
    const Quatf stands = fx.Read<LocalTransform>(walker).Value.Rotation;
    ASSERT_NE(frame, Quatf::Identity());

    ASSERT_EQ(PlaceEntity(world, walker, Vec3d(5.0f, 0.0f, 2.0f)), PlacementOutcome::Placed);

    EXPECT_EQ(fx.Read<LocalTransform>(walker).Value.Position, Vec3d(5.0f, 0.0f, 2.0f));
    EXPECT_EQ(fx.Read<GravityFrame>(walker).Rotation, frame);
    EXPECT_EQ(fx.Read<LocalTransform>(walker).Value.Rotation, stands);
}

TEST(Relocation, WhatIsDrawnBetweenTicksIsRelocatedInPlaceWithoutAStructuralChange)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId walker = fx.Spawn(Vec3d::Zero());
    world.AddComponent<WorldTransformHistory>(walker, WorldTransformHistory{});
    ASSERT_TRUE(world.HasComponent<RelocationSerial>(walker)) << "the history brings its serial";
    const std::uint64_t before = world.StructuralVersion();

    ASSERT_EQ(fx.Relocate(walker).Serial, 1u);

    EXPECT_EQ(world.StructuralVersion(), before);
}

TEST(Relocation, TheFrameRecordKeepsItsHighWaterAcrossAClear)
{
    RelocationWorld fx;
    World& world = fx.Entities();
    const EntityId root = fx.Spawn(Vec3d::Zero());
    (void)fx.SpawnChild(root, Vec3d(0.0f, 1.0f, 0.0f));

    (void)fx.Relocate(root);
    ClearFrameRelocations(world);
    (void)fx.Relocate(root, InverseRigidMapping(kMapping));

    EXPECT_EQ(world.GetResource<FrameRelocations>().All().size(), 2u);
    EXPECT_EQ(world.GetResource<FrameRelocations>().HighWater(), 2u) << "one relocation of a root and a child";
}
