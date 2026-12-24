#include <gtest/gtest.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

namespace
{
constexpr float kFixedDt = 1.0f / 60.0f;

const StoragePartitionSet& ActivePartitions()
{
    static const StoragePartitionSet partitions = []
    {
        StoragePartitionSet value;
        value.Add(StoragePartitionId::Default());
        return value;
    }();
    return partitions;
}

void SetUpPhysics(World& world)
{
    world.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(world);
}

EntityId SpawnAtIn(
    World& world,
    StoragePartitionId partition,
    const Vec3d& position)
{
    Transform3f transform;
    transform.Position = position;
    const EntityId entity = world.CreateEntity(partition);
    world.AddComponent<LocalTransform>(
        entity,
        LocalTransform{ transform });
    return entity;
}

EntityId SpawnAt(World& world, const Vec3d& position)
{
    return SpawnAtIn(world, StoragePartitionId::Default(), position);
}

void Tick(
    RigidBodyBinding& binding,
    World& ecs,
    PhysicsWorld& physics,
    int steps)
{
    for (int index = 0; index < steps; ++index)
    {
        binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
        physics.Step(kFixedDt);
        binding.SyncFromPhysics(ecs, ActivePartitions());
    }
}
} // namespace

TEST(RigidBodyBinding, DynamicEntityRestsOnStaticFloor)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId floor = SpawnAt(ecs, Vec3d::Zero());
    ecs.AddComponent<Collider>(
        floor,
        Collider{ CollisionShape::MakeBox(
            Vec3d(50.0f, 0.5f, 50.0f)) });

    const EntityId ball = SpawnAt(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    ecs.AddComponent<Collider>(
        ball,
        Collider{ CollisionShape::MakeSphere(0.5f) });
    ecs.AddComponent<RigidBody>(
        ball,
        RigidBody{
            BodyMotion::Dynamic,
            1.0f,
            Vec3d::Zero(),
            1.0f,
        });

    Tick(binding, ecs, physics, 240);

    EXPECT_EQ(binding.BodyCount(), 2u);
    const LocalTransform* rest = ecs.TryGet<LocalTransform>(ball);
    ASSERT_NE(rest, nullptr);
    EXPECT_NEAR(rest->Value.Position.Y, 1.0f, 0.05f);
}

TEST(RigidBodyBinding, AColliderGrowsWithItsEntitysScale)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    // A unit box on an entity scaled to a 50 by 2 by 50 slab, as a mesh would be.
    const EntityId floor = SpawnAt(ecs, Vec3d::Zero());
    ecs.TryGet<LocalTransform>(floor)->Value.Scale = Vec3d(50.0f, 2.0f, 50.0f);
    ecs.AddComponent<Collider>(
        floor,
        Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });

    // Twenty metres out: past the unscaled box, well inside the scaled one.
    const EntityId ball = SpawnAt(ecs, Vec3d(20.0f, 5.0f, 0.0f));
    ecs.AddComponent<Collider>(
        ball,
        Collider{ CollisionShape::MakeSphere(0.5f) });
    ecs.AddComponent<RigidBody>(
        ball,
        RigidBody{
            BodyMotion::Dynamic,
            1.0f,
            Vec3d::Zero(),
            1.0f,
        });

    Tick(binding, ecs, physics, 240);

    const LocalTransform* rest = ecs.TryGet<LocalTransform>(ball);
    ASSERT_NE(rest, nullptr);
    EXPECT_NEAR(rest->Value.Position.Y, 1.5f, 0.05f) << "the slab kept its unscaled size";
}

TEST(RigidBodyBinding, AScaledPrimitiveKeepsItsKind)
{
    CollisionShape box = CollisionShape::MakeBox(Vec3d(1.0f, 2.0f, 3.0f));
    box.Center = Vec3d(1.0f, 1.0f, 1.0f);
    const CollisionShape grown = ScaledCollisionShape(box, Vec3d(2.0f, -3.0f, 0.5f));
    EXPECT_EQ(grown.HalfExtents, Vec3d(2.0f, 6.0f, 1.5f));
    EXPECT_EQ(grown.Center, Vec3d(2.0f, -3.0f, 0.5f)) << "a mirrored centre is mirrored";

    // Turned a quarter about Y, the box's X runs along the entity's Z.
    box.Orientation = Quatf::FromAxisAngle(Vec3d(0, 1, 0), 1.5707963f);
    const CollisionShape turned = ScaledCollisionShape(box, Vec3d(2.0f, 1.0f, 4.0f));
    EXPECT_NEAR(turned.HalfExtents.X, 4.0f, 1e-4f);
    EXPECT_NEAR(turned.HalfExtents.Y, 2.0f, 1e-4f);
    EXPECT_NEAR(turned.HalfExtents.Z, 6.0f, 1e-4f);

    const CollisionShape sphere = ScaledCollisionShape(CollisionShape::MakeSphere(0.5f), Vec3d(1.0f, 3.0f, 2.0f));
    EXPECT_FLOAT_EQ(sphere.Radius, 1.5f);

    const CollisionShape capsule =
        ScaledCollisionShape(CollisionShape::MakeCapsule(0.5f, 1.0f), Vec3d(2.0f, 3.0f, 1.0f));
    EXPECT_FLOAT_EQ(capsule.Radius, 1.0f);
    EXPECT_FLOAT_EQ(capsule.HalfHeight, 3.0f);

    CollisionShape tilted = CollisionShape::MakeCapsule(0.5f, 1.0f);
    tilted.Orientation = Quatf::FromAxisAngle(Vec3d(0, 0, 1), 0.78539816f);
    const CollisionShape doubled = ScaledCollisionShape(tilted, Vec3d(2.0f, 2.0f, 2.0f));
    EXPECT_NEAR(doubled.Radius, 1.0f, 1e-4f) << "twice the size is twice every length, however it is turned";
    EXPECT_NEAR(doubled.HalfHeight, 2.0f, 1e-4f);

    EXPECT_EQ(ScaledCollisionShape(box, Vec3d::One()), box);
}

TEST(RigidBodyBinding, RemovingColliderRemovesBody)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId box = SpawnAt(ecs, Vec3d(0.0f, 1.0f, 0.0f));
    ecs.AddComponent<Collider>(
        box,
        Collider{ CollisionShape::MakeBox(
            Vec3d(0.5f, 0.5f, 0.5f)) });

    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(binding.BodyCount(), 1u);
    EXPECT_EQ(physics.BodyCount(), 1u);

    ecs.RemoveComponent<Collider>(box);
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(binding.BodyCount(), 0u);
    EXPECT_EQ(physics.BodyCount(), 0u);
}

TEST(RigidBodyBinding, BindingTeardownRemovesBodiesFromSharedWorld)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);

    {
        RigidBodyBinding binding(physics);
        const EntityId box =
            SpawnAt(ecs, Vec3d(0.0f, 1.0f, 0.0f));
        ecs.AddComponent<Collider>(
            box,
            Collider{ CollisionShape::MakeBox(
                Vec3d(0.5f, 0.5f, 0.5f)) });
        binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
        EXPECT_EQ(physics.BodyCount(), 1u);
    }

    EXPECT_EQ(physics.BodyCount(), 0u);
}

TEST(RigidBodyBinding, KinematicBodyFollowsAuthoredTransform)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId platform = SpawnAt(ecs, Vec3d::Zero());
    ecs.AddComponent<Collider>(
        platform,
        Collider{ CollisionShape::MakeBox(
            Vec3d(1.0f, 0.25f, 1.0f)) });
    ecs.AddComponent<RigidBody>(
        platform,
        RigidBody{
            BodyMotion::Kinematic,
            1.0f,
            Vec3d::Zero(),
            1.0f,
        });

    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    physics.Step(kFixedDt);

    ecs.TryGet<LocalTransform>(platform)->Value.Position =
        Vec3d(0.0f, 2.0f, 0.0f);
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(binding.BodyCount(), 1u);
}

namespace
{
EntityId KinematicBox(World& ecs, const Vec3d& position)
{
    const EntityId entity = SpawnAt(ecs, position);
    ecs.AddComponent<Collider>(entity, Collider{ CollisionShape::MakeBox(Vec3d(1.0f, 0.25f, 1.0f)) });
    ecs.AddComponent<RigidBody>(entity, RigidBody{ .Motion = BodyMotion::Kinematic });
    return entity;
}

bool Near(const Vec3d& a, const Vec3d& b, float tolerance)
{
    return (a - b).Magnitude() < tolerance;
}
} // namespace

TEST(RigidBodyBinding, AKinematicBodyMovesToItsTransformAtTheVelocityThatCoversIt)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);
    const EntityId platform = KinematicBox(ecs, Vec3d(0.0f, 0.0f, 0.0f));

    Tick(binding, ecs, physics, 1);
    const PhysicsBodyId body = ecs.TryGet<PhysicsBodyLink>(platform)->Body;
    EXPECT_EQ(physics.GetLinearVelocity(body), Vec3d::Zero()) << "a new body has no previous pose to move from";
    EXPECT_EQ(physics.GetAngularVelocity(body), Vec3d::Zero());

    const Quatf turned = Quatf::FromAxisAngle(Vec3d::Up(), 0.05f);
    ecs.TryGet<LocalTransform>(platform)->Value = Transform3f{ Vec3d(0.1f, 0.0f, 0.0f), turned, Vec3d::One() };
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_TRUE(Near(physics.GetBodyTransform(body).Position, Vec3d::Zero(), 1e-6f)) << "it gets there by moving";
    physics.Step(kFixedDt);
    binding.SyncFromPhysics(ecs, ActivePartitions());
    EXPECT_TRUE(Near(physics.GetBodyTransform(body).Position, Vec3d(0.1f, 0.0f, 0.0f), 1e-5f));
    EXPECT_TRUE(Near(physics.GetLinearVelocity(body), Vec3d(6.0f, 0.0f, 0.0f), 1e-3f));
    EXPECT_TRUE(Near(physics.GetAngularVelocity(body), Vec3d(0.0f, 3.0f, 0.0f), 1e-3f));
    EXPECT_EQ(ecs.TryGet<RigidBody>(platform)->LinearVelocity, Vec3d::Zero())
        << "a kinematic body's velocity is the backend's; the component's is a dynamic body's start";

    Tick(binding, ecs, physics, 1);
    EXPECT_TRUE(Near(physics.GetLinearVelocity(body), Vec3d::Zero(), 1e-4f)) << "held still, it stops";
    EXPECT_TRUE(Near(physics.GetAngularVelocity(body), Vec3d::Zero(), 1e-4f));
}

// The camera is drawn between ticks, and a body that was not would step against it.
TEST(RigidBodyBinding, WhatTheStepMovesIsDrawnBetweenTicks)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    ecs.RegisterComponent<WorldTransform>();
    ecs.RegisterComponent<WorldTransformHistory>();
    RigidBodyBinding binding(physics);
    const EntityId fixed = SpawnAt(ecs, Vec3d(0.0f, -5.0f, 0.0f));
    ecs.AddComponent<Collider>(fixed, Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });
    const EntityId platform = KinematicBox(ecs, Vec3d(5.0f, 0.0f, 0.0f));
    const EntityId crate = SpawnAt(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    ecs.AddComponent<Collider>(crate, Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });
    ecs.AddComponent<RigidBody>(crate, RigidBody{ .LinearVelocity = Vec3d(6.0f, 0.0f, 0.0f), .GravityScale = 0.0f });
    ecs.AddComponent<WorldTransform>(crate, WorldTransform{});
    const auto tick = [&] {
        Tick(binding, ecs, physics, 1);
        ecs.TryGet<WorldTransform>(crate)->Value = ecs.TryGet<LocalTransform>(crate)->Value;
        CaptureWorldTransformHistory(ecs, ActivePartitions(), false);
        return ecs.TryGet<LocalTransform>(crate)->Value.Position.X;
    };

    const float first = tick();
    EXPECT_FALSE(ecs.HasComponent<WorldTransformHistory>(fixed)) << "what never moves pays nothing";
    EXPECT_TRUE(ecs.HasComponent<WorldTransformHistory>(platform));
    ASSERT_TRUE(ecs.HasComponent<WorldTransformHistory>(crate));
    EXPECT_FLOAT_EQ(PresentationPoseOf(ecs, crate, 0.0).Position.X, first) << "drawn where it began, not at the origin";
    const float second = tick();
    ASSERT_GT(second, first + 0.05f);
    EXPECT_NEAR(PresentationPoseOf(ecs, crate, 0.5).Position.X, (first + second) * 0.5f, 1e-4f);
}

// A snapping history marks a pose nothing moved to, such as a replicated snap.
TEST(RigidBodyBinding, AKinematicBodyWhoseHistorySnapsIsSetThereWithoutVelocity)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    ecs.RegisterComponent<WorldTransformHistory>();
    RigidBodyBinding binding(physics);
    const EntityId platform = KinematicBox(ecs, Vec3d::Zero());
    WorldTransformHistory steady;
    steady.State = HistoryState::Steady;
    ecs.AddComponent<WorldTransformHistory>(platform, steady);
    Tick(binding, ecs, physics, 1);
    const PhysicsBodyId body = ecs.TryGet<PhysicsBodyLink>(platform)->Body;

    ecs.TryGet<LocalTransform>(platform)->Value.Position = Vec3d(0.1f, 0.0f, 0.0f);
    Tick(binding, ecs, physics, 1);
    ASSERT_TRUE(Near(physics.GetLinearVelocity(body), Vec3d(6.0f, 0.0f, 0.0f), 1e-3f));

    ecs.TryGet<LocalTransform>(platform)->Value.Position = Vec3d(500.0f, 0.0f, 0.0f);
    RequestTransformHistorySnap(ecs, platform);
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_TRUE(Near(physics.GetBodyTransform(body).Position, Vec3d(500.0f, 0.0f, 0.0f), 1e-3f));
    physics.Step(kFixedDt);
    EXPECT_TRUE(Near(physics.GetBodyTransform(body).Position, Vec3d(500.0f, 0.0f, 0.0f), 1e-3f));
    EXPECT_EQ(physics.GetLinearVelocity(body), Vec3d::Zero()) << "it never crossed the world between the two";
}

TEST(RigidBodyBinding, AKinematicBodyUnderWhatSnapsIsSetThereToo)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    ecs.RegisterComponent<WorldTransform>();
    ecs.RegisterComponent<Parent>();
    ecs.RegisterComponent<WorldTransformHistory>();
    RigidBodyBinding binding(physics);
    const EntityId carrier = SpawnAt(ecs, Vec3d::Zero());
    ecs.AddComponent<WorldTransform>(carrier, WorldTransform{});
    ecs.AddComponent<WorldTransformHistory>(carrier, WorldTransformHistory{});
    const EntityId shield = KinematicBox(ecs, Vec3d::Zero());
    ecs.AddComponent<WorldTransform>(shield, WorldTransform{});
    ecs.AddComponent<Parent>(shield, Parent{ carrier });
    Tick(binding, ecs, physics, 1);
    CaptureWorldTransformHistory(ecs, ActivePartitions(), false);
    const PhysicsBodyId body = ecs.TryGet<PhysicsBodyLink>(shield)->Body;

    for (const EntityId moved : { carrier, shield })
        ecs.TryGet<WorldTransform>(moved)->Value.Position = Vec3d(500.0f, 0.0f, 0.0f);
    RequestTransformHistorySnap(ecs, carrier);
    Tick(binding, ecs, physics, 1);
    EXPECT_TRUE(Near(physics.GetBodyTransform(body).Position, Vec3d(500.0f, 0.0f, 0.0f), 1e-3f));
    EXPECT_EQ(physics.GetLinearVelocity(body), Vec3d::Zero());
}

TEST(RigidBodyBinding, ReconcileSkipsWhenNothingStructuralChanged)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId box = SpawnAt(ecs, Vec3d(0.0f, 1.0f, 0.0f));
    ecs.AddComponent<Collider>(
        box,
        Collider{ CollisionShape::MakeBox(
            Vec3d(0.5f, 0.5f, 0.5f)) });

    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(binding.ReconcilePasses(), 1u);

    for (int index = 0; index < 10; ++index)
    {
        binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
        physics.Step(kFixedDt);
        binding.SyncFromPhysics(ecs, ActivePartitions());
    }
    EXPECT_EQ(binding.ReconcilePasses(), 1u);

    const EntityId second =
        SpawnAt(ecs, Vec3d(3.0f, 1.0f, 0.0f));
    ecs.AddComponent<Collider>(
        second,
        Collider{ CollisionShape::MakeBox(
            Vec3d(0.5f, 0.5f, 0.5f)) });
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(binding.ReconcilePasses(), 2u);
    EXPECT_EQ(binding.BodyCount(), 2u);
}

// Bodies exist only for entities in the active set, so reconciliation is gated
// on that set's structural version rather than the world's. Streaming a zone in
// or out of a resident-but-dormant state must not force a rescan of every
// collider in the world.
TEST(RigidBodyBinding, ChurnOutsideTheActiveSetDoesNotReconcile)
{
    constexpr StoragePartitionId kDormant{ 1 };

    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId box = SpawnAt(ecs, Vec3d(0.0f, 1.0f, 0.0f));
    ecs.AddComponent<Collider>(
        box,
        Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });

    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    ASSERT_EQ(binding.ReconcilePasses(), 1u);
    ASSERT_EQ(binding.BodyCount(), 1u);

    const EntityId sleeper =
        SpawnAtIn(ecs, kDormant, Vec3d(0.0f, 8.0f, 0.0f));
    ecs.AddComponent<Collider>(
        sleeper,
        Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });

    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(binding.ReconcilePasses(), 1u)
        << "a spawn outside the active set must not rescan the world";
    EXPECT_EQ(binding.BodyCount(), 1u);

    // The inverse: the entity was skipped, not lost. When its partition joins
    // the active set the body appears.
    StoragePartitionSet widened = ActivePartitions();
    widened.Add(kDormant);
    binding.SyncToPhysics(ecs, widened, kFixedDt);
    EXPECT_EQ(binding.ReconcilePasses(), 2u);
    EXPECT_EQ(binding.BodyCount(), 2u);

    // And churn inside the active set is still noticed.
    ecs.DestroyEntity(sleeper);
    binding.SyncToPhysics(ecs, widened, kFixedDt);
    EXPECT_EQ(binding.ReconcilePasses(), 3u);
    EXPECT_EQ(binding.BodyCount(), 1u);
}

TEST(RigidBodyBinding, BodyLinkTracksColliderLifetime)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId box = SpawnAt(ecs, Vec3d(0.0f, 1.0f, 0.0f));
    ecs.AddComponent<Collider>(
        box,
        Collider{ CollisionShape::MakeBox(
            Vec3d(0.5f, 0.5f, 0.5f)) });
    EXPECT_FALSE(ecs.HasComponent<PhysicsBodyLink>(box));

    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_TRUE(ecs.HasComponent<PhysicsBodyLink>(box));

    ecs.RemoveComponent<Collider>(box);
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_FALSE(ecs.HasComponent<PhysicsBodyLink>(box));
}

TEST(RigidBodyBinding, DestroyingEntityRemovesBody)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId box = SpawnAt(ecs, Vec3d(0.0f, 1.0f, 0.0f));
    ecs.AddComponent<Collider>(
        box,
        Collider{ CollisionShape::MakeBox(
            Vec3d(0.5f, 0.5f, 0.5f)) });
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(physics.BodyCount(), 1u);

    ecs.DestroyEntity(box);
    binding.SyncToPhysics(ecs, ActivePartitions(), kFixedDt);
    EXPECT_EQ(binding.BodyCount(), 0u);
    EXPECT_EQ(physics.BodyCount(), 0u);
}

TEST(RigidBodyBinding, DeterministicAcrossIdenticalRuns)
{
    const auto run = [](Vec3d& output)
    {
        PhysicsWorld physics;
        World ecs;
        SetUpPhysics(ecs);
        RigidBodyBinding binding(physics);

        const EntityId floor = SpawnAt(ecs, Vec3d::Zero());
        ecs.AddComponent<Collider>(
            floor,
            Collider{ CollisionShape::MakeBox(
                Vec3d(50.0f, 0.5f, 50.0f)) });
        const EntityId ball =
            SpawnAt(ecs, Vec3d(0.13f, 5.0f, -0.21f));
        ecs.AddComponent<Collider>(
            ball,
            Collider{ CollisionShape::MakeSphere(0.5f) });
        ecs.AddComponent<RigidBody>(
            ball,
            RigidBody{
                BodyMotion::Dynamic,
                1.0f,
                Vec3d::Zero(),
                1.0f,
            });

        Tick(binding, ecs, physics, 120);
        output = ecs.TryGet<LocalTransform>(ball)->Value.Position;
    };

    Vec3d first;
    Vec3d second;
    run(first);
    run(second);
    EXPECT_EQ(first.X, second.X);
    EXPECT_EQ(first.Y, second.Y);
    EXPECT_EQ(first.Z, second.Z);
}

TEST(RigidBodyBinding, StepSystemOwnsSingleSimulationBinding)
{
    EngineConfig config;
    RuntimeFrameLoop runtime;
    InputFrame input;
    PhysicsStepSystem step;

    World world;
    SetUpPhysics(world);
    const EntityId box = SpawnAt(world, Vec3d(0.0f, 1.0f, 0.0f));
    world.AddComponent<Collider>(
        box,
        Collider{ CollisionShape::MakeBox(
            Vec3d(0.5f, 0.5f, 0.5f)) });

    PhysicsContext context{
        .Config = config,
        .Runtime = runtime,
        .Time = FixedSimTime{},
        .Entities = world,
        .Partitions = ActivePartitions(),
        .Logic = nullptr,
    };
    step.Physics(context);

    EXPECT_EQ(step.GetRigidBodies().BodyCount(), 1u);
    EXPECT_FALSE(world.HasResource<RigidBodyBinding>());
}

TEST(RigidBodyBinding, AngularStateRoundTripsThroughComponents)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId top = SpawnAt(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    ecs.AddComponent<Collider>(
        top,
        Collider{ CollisionShape::MakeSphere(0.5f) });
    RigidBody body;
    body.Motion = BodyMotion::Dynamic;
    body.GravityScale = 0.0f;
    body.AngularVelocity = Vec3d(0.0f, 4.0f, 0.0f);
    ecs.AddComponent<RigidBody>(top, body);

    Tick(binding, ecs, physics, 10);

    const RigidBody* pulled = ecs.TryGet<RigidBody>(top);
    ASSERT_NE(pulled, nullptr);
    EXPECT_NEAR(pulled->AngularVelocity.Y, 4.0f, 0.25f);
    const LocalTransform* transform =
        ecs.TryGet<LocalTransform>(top);
    ASSERT_NE(transform, nullptr);
    EXPECT_NEAR(transform->Value.Position.Y, 5.0f, 1e-3f);
}

TEST(RigidBodyBinding, RuntimeGravityScaleEditActsNextTick)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    RigidBodyBinding binding(physics);

    const EntityId ball = SpawnAt(ecs, Vec3d(0.0f, 50.0f, 0.0f));
    ecs.AddComponent<Collider>(
        ball,
        Collider{ CollisionShape::MakeSphere(0.5f) });
    ecs.AddComponent<RigidBody>(
        ball,
        RigidBody{
            BodyMotion::Dynamic,
            1.0f,
            Vec3d::Zero(),
            1.0f,
        });

    Tick(binding, ecs, physics, 30);
    const float fallingSpeed =
        ecs.TryGet<RigidBody>(ball)->LinearVelocity.Y;
    EXPECT_LT(fallingSpeed, -1.0f);

    ecs.TryGet<RigidBody>(ball)->GravityScale = 0.0f;
    Tick(binding, ecs, physics, 1);

    EXPECT_GT(
        ecs.TryGet<RigidBody>(ball)->LinearVelocity.Y,
        fallingSpeed * 1.001f);
}

TEST(RigidBodyBinding, AnEvictedPartitionIsNoLongerHeldEvenWhenItHadNoBodies)
{
    World world;
    SetUpPhysics(world);
    PhysicsWorld physics;
    RigidBodyBinding binding(physics);
    const StoragePartitionId zone = StoragePartitionId::Default();

    binding.SyncToPhysics(world, ActivePartitions(), kFixedDt);
    ASSERT_TRUE(binding.HoldsBodiesOf(zone));
    binding.EvictPartition(world, zone);
    EXPECT_FALSE(binding.HoldsBodiesOf(zone));

    binding.SyncToPhysics(world, ActivePartitions(), kFixedDt);
    ASSERT_TRUE(binding.HoldsBodiesOf(zone));
    binding.EvictAll(world);
    EXPECT_FALSE(binding.HoldsBodiesOf(zone));
}
