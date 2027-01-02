#include "LimbedBody.h"

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MotionChannels.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <physics/components/CharacterMoverLink.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <physics/components/VehicleState.h>
#include <time/ActorTime.h>
#include <world/WorldComponentRegistration.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <array>
#include <numbers>

// The live backend copies of a relocated entity: a rigid body's pose and
// velocities are pulled from the backend each step, and a character's position
// is its mover's, so both must be moved there or the next step undoes the move.
namespace
{
    constexpr StoragePartitionId kHere{ 1 };
    constexpr StoragePartitionId kThere{ 2 };
    const Quatf kQuarterTurn = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f);
    const Transform3f kMapping{ Vec3d(50.0f, 0.0f, 0.0f), kQuarterTurn, Vec3d::One() };

    bool Near(const Vec3d& a, const Vec3d& b, float tolerance = 1e-3f) { return (a - b).Magnitude() < tolerance; }

    struct PhysicsRelocationWorld
    {
        PhysicsWorld Physics;
        World Entities;
        RigidBodyBinding Bodies{ Physics };
        CharacterMoverPool Movers{ Physics };
        StoragePartitionSet Active;

        PhysicsRelocationWorld()
        {
            ComponentStorageTraits<LocalTransform>::Register(Entities);
            RegisterPhysicsComponents(Entities);
            Entities.RegisterComponent<RelocationSerial>();
            Entities.RegisterComponent<MotionRequest>();
            Entities.RegisterComponent<KinematicState>();
            Entities.RegisterComponent<SupportState>();
            Entities.RegisterComponent<ActorTimeDilated>();
            RegisterWorldRelocation(Entities);
            RegisterPhysicsRelocation(Entities);
            InstallPhysicsBackendRelocation(Entities, Physics, Movers);
            Active.Add(StoragePartitionId::Default());
            Active.Add(kHere);
            Active.Add(kThere);
        }

        EntityId Spawn(const Vec3d& position)
        {
            const Transform3f pose{ position, Quatf::Identity(), Vec3d::One() };
            const EntityId entity = Entities.CreateEntity(kHere);
            Entities.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            Entities.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            return entity;
        }

        RelocationResult Relocate(EntityId entity)
        {
            return RelocateEntity(Entities, entity, RigidRelocation{ .Mapping = kMapping });
        }
    };
}

TEST(PhysicsRelocation, ALiveBodyIsTeleportedWithItsVelocitiesTurnedAndKeepsItsBody)
{
    PhysicsRelocationWorld fx;
    const EntityId crate = fx.Spawn(Vec3d(0.0f, 5.0f, 0.0f));
    fx.Entities.AddComponent<Collider>(crate, Collider{ CollisionShape::MakeSphere(0.25f) });
    RigidBody body;
    body.LinearVelocity = Vec3d(4.0f, 0.0f, 0.0f);
    body.GravityScale = 0.0f;
    body.LinearDamping = 0.0f;
    fx.Entities.AddComponent<RigidBody>(crate, body);
    fx.Bodies.SyncToPhysics(fx.Entities, fx.Active, 0.25f);
    const PhysicsBodyId id = fx.Entities.TryGet<PhysicsBodyLink>(crate)->Body;

    ASSERT_EQ(fx.Relocate(crate).Outcome, RelocationOutcome::Relocated);

    const Vec3d arrived = kMapping.TransformPoint(Vec3d(0.0f, 5.0f, 0.0f));
    const Vec3d turned = kQuarterTurn.RotateVector(Vec3d(4.0f, 0.0f, 0.0f));
    EXPECT_TRUE(Near(fx.Physics.GetBodyTransform(id).Position, arrived));
    EXPECT_TRUE(Near(fx.Physics.GetLinearVelocity(id), turned));

    fx.Bodies.SyncToPhysics(fx.Entities, fx.Active, 0.25f);
    fx.Physics.Step(0.25f);
    fx.Bodies.SyncFromPhysics(fx.Entities, fx.Active);
    EXPECT_EQ(fx.Entities.TryGet<PhysicsBodyLink>(crate)->Body, id) << "a move between active zones keeps the body";
    EXPECT_TRUE(Near(fx.Entities.TryGet<LocalTransform>(crate)->Value.Position, arrived + turned * 0.25f, 1e-2f))
        << "the next step carries on from the far side";
}

TEST(PhysicsRelocation, AKeptVehiclesLeanAxisTurns)
{
    PhysicsRelocationWorld fx;
    const EntityId car = fx.Spawn(Vec3d(0.0f, 5.0f, 0.0f));
    VehicleState state{ .Known = true };
    state.Last.LeanAxis = Vec3d(1.0f, 0.0f, 0.0f);
    fx.Entities.AddComponent<VehicleState>(car, state);

    ASSERT_EQ(fx.Relocate(car).Outcome, RelocationOutcome::Relocated);

    EXPECT_TRUE(Near(fx.Entities.TryGet<VehicleState>(car)->Last.LeanAxis,
                     kQuarterTurn.RotateVector(Vec3d(1.0f, 0.0f, 0.0f))));
}

TEST(PhysicsRelocation, ACharacterMoverFollowsItsTransformAndKeepsItsMover)
{
    PhysicsRelocationWorld fx;
    const EntityId walker = fx.Spawn(Vec3d(0.0f, 2.0f, 0.0f));
    fx.Entities.AddComponent<CharacterController>(walker, CharacterController{});
    fx.Entities.AddComponent<MotionRequest>(walker, MotionRequest{});
    fx.Entities.AddComponent<KinematicState>(walker, KinematicState{});
    fx.Entities.AddComponent<SupportState>(walker, SupportState{});
    fx.Movers.Reconcile(fx.Entities, fx.Active);
    const std::uint32_t slot = fx.Entities.TryGet<CharacterMoverLink>(walker)->MoverSlot;

    ASSERT_EQ(fx.Relocate(walker).Outcome, RelocationOutcome::Relocated);
    fx.Movers.Reconcile(fx.Entities, fx.Active);
    ASSERT_TRUE(fx.Movers.Step(fx.Entities, walker, MotionRequest{ .GravityScale = 0.0f }, { 1.0f / 60.0f }));

    EXPECT_EQ(fx.Entities.TryGet<CharacterMoverLink>(walker)->MoverSlot, slot);
    EXPECT_TRUE(Near(fx.Entities.TryGet<LocalTransform>(walker)->Value.Position,
                     kMapping.TransformPoint(Vec3d(0.0f, 2.0f, 0.0f))))
        << "a sweep starts from where the mover was moved to, not from the side it left";
}

TEST(PhysicsRelocation, APlacementTellsTheBodyAndTheMoverThroughTheSameMirrors)
{
    PhysicsRelocationWorld fx;
    const EntityId crate = fx.Spawn(Vec3d(0.0f, 5.0f, 0.0f));
    fx.Entities.AddComponent<Collider>(crate, Collider{ CollisionShape::MakeSphere(0.25f) });
    RigidBody body;
    body.GravityScale = 0.0f;
    fx.Entities.AddComponent<RigidBody>(crate, body);
    fx.Bodies.SyncToPhysics(fx.Entities, fx.Active, 0.25f);
    const PhysicsBodyId id = fx.Entities.TryGet<PhysicsBodyLink>(crate)->Body;
    const EntityId walker = fx.Spawn(Vec3d(0.0f, 2.0f, 0.0f));
    fx.Entities.AddComponent<CharacterController>(walker, CharacterController{});
    fx.Entities.AddComponent<MotionRequest>(walker, MotionRequest{});
    fx.Entities.AddComponent<KinematicState>(walker, KinematicState{});
    fx.Entities.AddComponent<SupportState>(walker, SupportState{});
    fx.Movers.Reconcile(fx.Entities, fx.Active);

    ASSERT_EQ(PlaceEntity(fx.Entities, crate, Vec3d(3.0f, 5.0f, 0.0f)), PlacementOutcome::Placed);
    ASSERT_EQ(PlaceEntity(fx.Entities, walker, Vec3d(-3.0f, 2.0f, 0.0f)), PlacementOutcome::Placed);

    EXPECT_TRUE(Near(fx.Physics.GetBodyTransform(id).Position, Vec3d(3.0f, 5.0f, 0.0f)));
    ASSERT_TRUE(fx.Movers.Step(fx.Entities, walker, MotionRequest{ .GravityScale = 0.0f }, { 1.0f / 60.0f }));
    EXPECT_TRUE(Near(fx.Entities.TryGet<LocalTransform>(walker)->Value.Position, Vec3d(-3.0f, 2.0f, 0.0f)))
        << "the mover sweeps from where it was placed";
}

// A moving kinematic body put somewhere else by a placement or a link is set
// there with no velocity: it neither sweeps the world between nor flings what it meets.
TEST(PhysicsRelocation, AMovingKinematicBodyIsSetDownWithoutVelocity)
{
    for (const bool placed : { true, false })
    {
        PhysicsRelocationWorld fx;
        const EntityId lift = fx.Spawn(Vec3d(0.0f, 5.0f, 0.0f));
        fx.Entities.AddComponent<Collider>(lift, Collider{ CollisionShape::MakeBox(Vec3d(1.0f, 0.25f, 1.0f)) });
        fx.Entities.AddComponent<RigidBody>(lift, RigidBody{ .Motion = BodyMotion::Kinematic });
        fx.Bodies.SyncToPhysics(fx.Entities, fx.Active, 0.25f);
        fx.Physics.Step(0.25f);
        const PhysicsBodyId id = fx.Entities.TryGet<PhysicsBodyLink>(lift)->Body;
        fx.Entities.TryGet<LocalTransform>(lift)->Value.Position = Vec3d(1.0f, 5.0f, 0.0f);
        fx.Entities.TryGet<WorldTransform>(lift)->Value.Position = Vec3d(1.0f, 5.0f, 0.0f);
        fx.Bodies.SyncToPhysics(fx.Entities, fx.Active, 0.25f);
        fx.Physics.Step(0.25f);
        ASSERT_TRUE(Near(fx.Physics.GetLinearVelocity(id), Vec3d(4.0f, 0.0f, 0.0f)));

        const Vec3d arrived = placed ? Vec3d(-30.0f, 5.0f, 0.0f) : kMapping.TransformPoint(Vec3d(1.0f, 5.0f, 0.0f));
        if (placed)
            ASSERT_EQ(PlaceEntity(fx.Entities, lift, arrived), PlacementOutcome::Placed);
        else
            ASSERT_EQ(fx.Relocate(lift).Outcome, RelocationOutcome::Relocated);
        EXPECT_TRUE(Near(fx.Physics.GetBodyTransform(id).Position, arrived)) << (placed ? "placed" : "relocated");
        EXPECT_EQ(fx.Physics.GetLinearVelocity(id), Vec3d::Zero()) << (placed ? "placed" : "relocated");

        fx.Bodies.SyncToPhysics(fx.Entities, fx.Active, 0.25f);
        fx.Physics.Step(0.25f);
        EXPECT_TRUE(Near(fx.Physics.GetBodyTransform(id).Position, arrived)) << (placed ? "placed" : "relocated");
        EXPECT_EQ(fx.Physics.GetLinearVelocity(id), Vec3d::Zero()) << "the next step moves it from where it was set down";
    }
}

// By a link, which turns them, or by a placement, which does not.
TEST(PhysicsRelocation, TheOthersOfAGroupGoWithTheirLeader)
{
    for (const bool placed : { true, false })
    {
        SCOPED_TRACE(placed ? "placed" : "relocated");
        PhysicsRelocationWorld fx;
        const EntityId crate = fx.Spawn(Vec3d(0.0f, 5.0f, 0.0f));
        fx.Entities.AddComponent<Collider>(crate, Collider{ CollisionShape::MakeSphere(0.25f) });
        fx.Entities.AddComponent<RigidBody>(crate, RigidBody{ .LinearVelocity = Vec3d(4.0f, 0.0f, 0.0f), .GravityScale = 0.0f });
        fx.Bodies.SyncToPhysics(fx.Entities, fx.Active, 0.25f);
        const std::array limbs{ Limb{ .At = Vec3d(1.0f, 0.0f, 0.0f) }, Limb{ .At = Vec3d(0.0f, -1.0f, 0.5f) } };
        const LimbedBody made = GiveLimbs(fx.Physics, fx.Entities.TryGet<PhysicsBodyLink>(crate)->Body, limbs);

        const Vec3d to(-30.0f, 5.0f, 0.0f);
        const Transform3f mapping = placed ? Transform3f{ to - Vec3d(0.0f, 5.0f, 0.0f), Quatf::Identity(), Vec3d::One() } : kMapping;
        if (placed)
            ASSERT_EQ(PlaceEntity(fx.Entities, crate, to), PlacementOutcome::Placed);
        else
            ASSERT_EQ(fx.Relocate(crate).Outcome, RelocationOutcome::Relocated);

        for (std::size_t limb = 0; limb < limbs.size(); ++limb)
        {
            const Vec3d expected = mapping.TransformPoint(Vec3d(0.0f, 5.0f, 0.0f) + limbs[limb].At);
            EXPECT_TRUE(Near(fx.Physics.GetBodyTransform(made.Limbs[limb]).Position, expected));
            EXPECT_TRUE(Near(fx.Physics.GetLinearVelocity(made.Limbs[limb]),
                             mapping.Rotation.RotateVector(Vec3d(4.0f, 0.0f, 0.0f))));
        }
    }
}

TEST(PhysicsRelocation, AGroupOfAnEntityWithNoRigidBodyIsTurnedWhereItMoves)
{
    PhysicsRelocationWorld fx;
    const EntityId entity = fx.Spawn(Vec3d(0.0f, 5.0f, 0.0f));
    const PhysicsBodyId body = fx.Physics.AddBody(
        LooseBox(Vec3d(0.2f, 0.2f, 0.2f), Vec3d(0.0f, 5.0f, 0.0f), 10.0f, PackEntity(entity)));
    fx.Physics.SetLinearVelocity(body, Vec3d(4.0f, 0.0f, 0.0f));
    fx.Entities.AddComponent<PhysicsBodyLink>(entity, { body });
    const std::array limbs{ Limb{ .At = Vec3d(1.0f, 0.0f, 0.0f) } };
    const LimbedBody made = GiveLimbs(fx.Physics, body, limbs);
    ASSERT_EQ(fx.Relocate(entity).Outcome, RelocationOutcome::Relocated);
    for (const PhysicsBodyId one : made.All())
        EXPECT_TRUE(Near(fx.Physics.GetLinearVelocity(one), kQuarterTurn.RotateVector(Vec3d(4.0f, 0.0f, 0.0f))));
}
