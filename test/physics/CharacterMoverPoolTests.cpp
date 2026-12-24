#include <gtest/gtest.h>

#include <algorithm>
#include <tuple>

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <physics/components/CharacterController.h>
#include <physics/components/CharacterMoverLink.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <time/ActorTime.h>
#include <world/SimulationAuthority.h>
#include <world/SimulationTimeline.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>

namespace
{
constexpr float kFixedDt = 1.0f / 60.0f;
const Vec3d kGravity(0.0f, -9.81f, 0.0f);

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
    world.RegisterComponent<MotionRequest>();
    world.RegisterComponent<KinematicState>();
    world.RegisterComponent<SupportState>();
    world.RegisterComponent<ActorTimeDilated>();
}

EntityId SpawnCharacterIn(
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
    world.AddComponent<CharacterController>(
        entity,
        CharacterController{});
    world.AddComponent<MotionRequest>(entity, MotionRequest{});
    world.AddComponent<KinematicState>(entity, KinematicState{});
    world.AddComponent<SupportState>(entity, SupportState{});
    return entity;
}

EntityId SpawnCharacter(World& world, const Vec3d& position)
{
    return SpawnCharacterIn(
        world,
        StoragePartitionId::Default(),
        position);
}

// Stands in for the locomotion and composition systems: carry the achieved
// velocity forward, integrate gravity, and cancel descent while standing. The
// motor owns no velocity of its own, so something has to.
void StepLocomotion(World& world, EntityId entity)
{
    const KinematicState* kinematic = world.TryGet<KinematicState>(entity);
    const SupportState* support = world.TryGet<SupportState>(entity);
    MotionRequest* request = world.TryGet<MotionRequest>(entity);
    if (kinematic == nullptr || support == nullptr || request == nullptr)
        return;

    Vec3d velocity = kinematic->Velocity;
    if (support->Kind == SupportKind::Stable && velocity.Y < 0.0f)
        velocity.Y = 0.0f;
    velocity.Y += static_cast<float>(kGravity.Y) * kFixedDt;
    request->Velocity = velocity;
}

void AddStaticFloor(PhysicsWorld& world)
{
    BodyDesc floor;
    floor.Shape = CollisionShape::MakeBox(
        Vec3d(50.0f, 0.5f, 50.0f));
    floor.Motion = BodyMotion::Static;
    floor.Layer = CollisionLayer::Static;
    (void)world.AddBody(floor);
}
} // namespace

TEST(CharacterMoverPool, CreatesLinkAndDrivesMoverOntoFloor)
{
    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId player =
        SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.MoverCount(), 1u);
    EXPECT_TRUE(ecs.HasComponent<CharacterMoverLink>(player));

    for (int index = 0; index < 240; ++index)
    {
        pool.Reconcile(ecs, ActivePartitions());
        StepLocomotion(ecs, player);
        pool.Drive(ecs, ActivePartitions(), kFixedDt);
    }

    const LocalTransform* rest = ecs.TryGet<LocalTransform>(player);
    ASSERT_NE(rest, nullptr);
    EXPECT_NEAR(rest->Value.Position.Y, 1.4f, 0.05f);
}

TEST(CharacterMoverPool, AControllersMassAndPushStrengthAreWhatItMeetsABodyWith)
{
    // How fast a 70 kg crate and a character go once one has been in the other's way for a few ticks.
    struct Met
    {
        float Crate = 0.0f;
        float Character = 0.0f;
    };
    const auto meet = [](const CharacterController& controller, float crateSpeed, float walk) {
        PhysicsWorld physics;
        World ecs;
        SetUpPhysics(ecs);
        CharacterMoverPool pool(physics);
        const EntityId character = SpawnCharacter(ecs, Vec3d::Zero());
        *ecs.TryGet<CharacterController>(character) = controller;
        BodyDesc desc;
        desc.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
        desc.Position = Vec3d(0.9f, 0.02f, 0.0f);
        desc.Motion = BodyMotion::Dynamic;
        desc.Mass = 70.0f;
        desc.GravityScale = 0.0f;
        const PhysicsBodyId crate = physics.AddBody(desc);
        physics.SetLinearVelocity(crate, Vec3d(-crateSpeed, 0.0f, 0.0f));
        ecs.TryGet<KinematicState>(character)->Velocity.X = walk;
        for (int tick = 0; tick < 20; ++tick)
        {
            physics.Step(kFixedDt);
            pool.Reconcile(ecs, ActivePartitions());
            ecs.TryGet<MotionRequest>(character)->Velocity = ecs.TryGet<KinematicState>(character)->Velocity;
            pool.Drive(ecs, ActivePartitions(), kFixedDt);
        }
        return Met{ physics.GetLinearVelocity(crate).X, ecs.TryGet<KinematicState>(character)->Velocity.X };
    };

    CharacterController heavy;
    heavy.Mass = 630.0f;
    EXPECT_NEAR(meet(CharacterController{}, 10.0f, 0.0f).Character, -5.0f, 0.1f);
    EXPECT_NEAR(meet(heavy, 10.0f, 0.0f).Character, -1.0f, 0.05f);

    CharacterController strong;
    strong.PushStrength = 300.0f;
    const float pushed = meet(CharacterController{}, 0.0f, 2.0f).Crate;
    EXPECT_GT(pushed, 0.0f);
    EXPECT_GT(meet(strong, 0.0f, 2.0f).Crate, 2.0f * pushed);
}

TEST(CharacterMoverPool, SupportSaysWhatTheGroundIsMadeOfAndHowFastItWasMet)
{
    PhysicsWorld physics;
    BodyDesc floor;
    floor.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
    floor.Motion = BodyMotion::Static;
    floor.Layer = CollisionLayer::Static;
    floor.SurfaceKind = GameplayTagId{ 9 };
    floor.Friction = 0.02f;
    (void)physics.AddBody(floor);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);
    const EntityId player = SpawnCharacter(ecs, Vec3d(0.0f, 3.0f, 0.0f));
    const auto step = [&](Vec3d velocity)
    {
        pool.Reconcile(ecs, ActivePartitions());
        ecs.TryGet<MotionRequest>(player)->Velocity = velocity;
        pool.Drive(ecs, ActivePartitions(), kFixedDt);
        return *ecs.TryGet<SupportState>(player);
    };
    EXPECT_FALSE(step(Vec3d::Zero()).SurfaceKind.IsValid()) << "it is in the air";
    SupportState support;
    for (int tick = 0; tick < 60 && support.Kind != SupportKind::Stable; ++tick)
        support = step(Vec3d(0.0f, -4.0f, 0.0f));
    ASSERT_EQ(support.Kind, SupportKind::Stable);
    EXPECT_EQ(support.SurfaceKind, GameplayTagId{ 9 });
    EXPECT_FLOAT_EQ(support.SurfaceFriction, 0.02f);
    EXPECT_NEAR(support.ArrivalSpeed, 4.0f, 1e-3f);
    EXPECT_NEAR(step(Vec3d(0.0f, -1.0f, 0.0f)).ArrivalSpeed, 4.0f, 1e-3f) << "it is still on the ground it came to";
    support = step(Vec3d(0.0f, 20.0f, 0.0f));
    EXPECT_FALSE(support.SurfaceKind.IsValid()) << "it has left the ground";
    EXPECT_FLOAT_EQ(support.ArrivalSpeed, 0.0f);
}

TEST(CharacterMoverPool, GroundMovingAwayIsMetMoreSlowly)
{
    PhysicsWorld physics;
    BodyDesc lift;
    lift.Shape = CollisionShape::MakeBox(Vec3d(5.0f, 0.5f, 5.0f));
    lift.Motion = BodyMotion::Kinematic;
    const PhysicsBodyId body = physics.AddBody(lift);
    physics.SetLinearVelocity(body, Vec3d(0.0f, -3.0f, 0.0f));

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);
    const EntityId player = SpawnCharacter(ecs, Vec3d(0.0f, 3.0f, 0.0f));
    for (int tick = 0; tick < 60 && ecs.TryGet<SupportState>(player)->Kind != SupportKind::Stable; ++tick)
    {
        pool.Reconcile(ecs, ActivePartitions());
        ecs.TryGet<MotionRequest>(player)->Velocity = Vec3d(0.0f, -5.0f, 0.0f);
        pool.Drive(ecs, ActivePartitions(), kFixedDt);
    }
    ASSERT_EQ(ecs.TryGet<SupportState>(player)->Kind, SupportKind::Stable);
    EXPECT_NEAR(ecs.TryGet<SupportState>(player)->ArrivalSpeed, 2.0f, 1e-3f);
}

TEST(CharacterMoverPool, UpwardRequestLaunchesMoverUpward)
{
    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId player =
        SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));

    for (int index = 0; index < 240; ++index)
    {
        pool.Reconcile(ecs, ActivePartitions());
        StepLocomotion(ecs, player);
        pool.Drive(ecs, ActivePartitions(), kFixedDt);
    }
    const float restY =
        ecs.TryGet<LocalTransform>(player)->Value.Position.Y;
    ASSERT_EQ(
        ecs.TryGet<SupportState>(player)->Kind,
        SupportKind::Stable);

    // The composed request is the only way in: an upward velocity is what a
    // jump reduces to by the time the motor sees it.
    ecs.TryGet<MotionRequest>(player)->Velocity = Vec3d(0.0f, 5.0f, 0.0f);

    float peakY = restY;
    for (int index = 0; index < 30; ++index)
    {
        pool.Drive(ecs, ActivePartitions(), kFixedDt);
        peakY = std::max(
            peakY,
            ecs.TryGet<LocalTransform>(player)->Value.Position.Y);
        StepLocomotion(ecs, player);
    }
    EXPECT_GT(peakY, restY + 0.1f);
}

// Off a ledge lower than the snap distance: pulled down to the floor below, or left at
// the ledge's height.
TEST(CharacterMoverPool, ARequestSaysWhetherTheGroundMayPullTheCharacterDown)
{
    const auto walkOff = [](bool allowSnap) {
        PhysicsWorld physics;
        AddStaticFloor(physics); // top at y = 0.5
        BodyDesc ledge;
        ledge.Shape = CollisionShape::MakeBox(Vec3d(1.5f, 0.35f, 1.5f));
        ledge.Position = Vec3d(-1.5f, 0.35f, 0.0f); // top at y = 0.7, edge at x = 0
        ledge.Motion = BodyMotion::Static;
        ledge.Layer = CollisionLayer::Static;
        (void)physics.AddBody(ledge);

        World ecs;
        SetUpPhysics(ecs);
        CharacterMoverPool pool(physics);
        const EntityId walker = SpawnCharacter(ecs, Vec3d(-1.0f, 1.65f, 0.0f));
        pool.Reconcile(ecs, ActivePartitions());
        for (int index = 0; index < 30; ++index)
        {
            StepLocomotion(ecs, walker);
            pool.Drive(ecs, ActivePartitions(), kFixedDt);
        }
        EXPECT_EQ(ecs.TryGet<SupportState>(walker)->Kind, SupportKind::Stable);

        MotionRequest& request = *ecs.TryGet<MotionRequest>(walker);
        request.Velocity = Vec3d(3.0f, 0.0f, 0.0f);
        request.GravityScale = 0.0f;
        request.AllowGroundSnap = allowSnap;
        for (int index = 0; index < 60; ++index)
            pool.Drive(ecs, ActivePartitions(), kFixedDt);
        const Vec3d stands = ecs.TryGet<LocalTransform>(walker)->Value.Position;
        EXPECT_GT(stands.X, 1.0f);
        return stands.Y;
    };
    EXPECT_NEAR(walkOff(true), 1.4f, 0.05f);
    EXPECT_NEAR(walkOff(false), 1.6f, 0.05f);
}

TEST(CharacterMoverPool, ReconcileGateHoldsWhenNothingStructuralChanged)
{
    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.ReconcilePasses(), 1u);

    for (int index = 0; index < 10; ++index)
    {
        pool.Reconcile(ecs, ActivePartitions());
        pool.Drive(ecs, ActivePartitions(), kFixedDt);
    }
    EXPECT_EQ(pool.ReconcilePasses(), 1u);
}

// Movers exist only for controllers in the active set, so reconciliation is
// gated on that set's structural version rather than the world's.
TEST(CharacterMoverPool, ChurnOutsideTheActiveSetDoesNotReconcile)
{
    constexpr StoragePartitionId kDormant{ 1 };

    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    ASSERT_EQ(pool.ReconcilePasses(), 1u);
    ASSERT_EQ(pool.MoverCount(), 1u);

    const EntityId sleeper =
        SpawnCharacterIn(ecs, kDormant, Vec3d(20.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.ReconcilePasses(), 1u)
        << "a spawn outside the active set must not rescan the world";
    EXPECT_EQ(pool.MoverCount(), 1u);
    EXPECT_FALSE(ecs.HasComponent<CharacterMoverLink>(sleeper));

    // The inverse: the controller was skipped, not lost.
    StoragePartitionSet widened = ActivePartitions();
    widened.Add(kDormant);
    pool.Reconcile(ecs, widened);
    EXPECT_EQ(pool.ReconcilePasses(), 2u);
    EXPECT_EQ(pool.MoverCount(), 2u);
    EXPECT_TRUE(ecs.HasComponent<CharacterMoverLink>(sleeper));
}

TEST(CharacterMoverPool, SetPositionUpdatesMoverAndTransformTogether)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId player = SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    const Vec3d thresholdClamp{ -0.35f, 2.0f, 1.0f };
    ASSERT_TRUE(pool.SetPosition(ecs, player, thresholdClamp));
    EXPECT_EQ(ecs.TryGet<LocalTransform>(player)->Value.Position, thresholdClamp);

    ecs.SetResource(WorldGravity{ .Strength = 0.0f });
    pool.Drive(ecs, ActivePartitions(), 0.0f);
    EXPECT_EQ(ecs.TryGet<LocalTransform>(player)->Value.Position, thresholdClamp);
}

TEST(CharacterMoverPool, ReleasesMoverWhenControllerRemoved)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId player =
        SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.MoverCount(), 1u);

    ecs.RemoveComponent<CharacterController>(player);
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.MoverCount(), 0u);
    EXPECT_FALSE(ecs.HasComponent<CharacterMoverLink>(player));
}

TEST(CharacterMoverPool, ReleasesMoverWhenEntityDestroyed)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId player =
        SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.MoverCount(), 1u);

    ecs.DestroyEntity(player);
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.MoverCount(), 0u);
}

TEST(CharacterMoverPool, SlotReusedAfterRelease)
{
    PhysicsWorld physics;
    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId first =
        SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    const uint32_t firstSlot =
        ecs.TryGet<CharacterMoverLink>(first)->MoverSlot;

    ecs.DestroyEntity(first);
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.MoverCount(), 0u);

    const EntityId second =
        SpawnCharacter(ecs, Vec3d(1.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_EQ(pool.MoverCount(), 1u);
    EXPECT_EQ(
        ecs.TryGet<CharacterMoverLink>(second)->MoverSlot,
        firstSlot);
}

//=============================================================================
// The seam prediction replay stands on
//
// Replay re-runs the ticks a client has not had answered yet. It has to move
// the pawn through the code the live tick uses, and it has to be able to put
// the pawn back where the authority says it was first -- so both operations
// are pinned here against the chunk-driven path they must agree with.
//=============================================================================

TEST(CharacterMoverPoolStep, MovesOneCharacterExactlyAsDriveDoes)
{
    const auto run = [](bool useStep) {
        PhysicsWorld physics;
        AddStaticFloor(physics);

        World ecs;
        SetUpPhysics(ecs);
        CharacterMoverPool pool(physics);

        const EntityId player = SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
        pool.Reconcile(ecs, ActivePartitions());

        for (int index = 0; index < 120; ++index)
        {
            pool.Reconcile(ecs, ActivePartitions());
            StepLocomotion(ecs, player);
            if (useStep)
            {
                const MotionRequest request = *ecs.TryGet<MotionRequest>(player);
                EXPECT_TRUE(pool.Step(ecs, player, request, { kFixedDt }));
            }
            else
            {
                pool.Drive(ecs, ActivePartitions(), kFixedDt);
            }
        }

        return std::tuple{ ecs.TryGet<LocalTransform>(player)->Value.Position,
                           ecs.TryGet<KinematicState>(player)->Velocity,
                           ecs.TryGet<SupportState>(player)->Kind };
    };

    const auto [drivePos, driveVel, driveSupport] = run(false);
    const auto [stepPos, stepVel, stepSupport] = run(true);

    // Exact: it is the same sweep over the same geometry on the same machine.
    // Anything else means replay and the live tick are two rulebooks.
    EXPECT_EQ(stepPos.X, drivePos.X);
    EXPECT_EQ(stepPos.Y, drivePos.Y);
    EXPECT_EQ(stepPos.Z, drivePos.Z);
    EXPECT_EQ(stepVel.Y, driveVel.Y);
    EXPECT_EQ(stepSupport, driveSupport);
}

TEST(CharacterMoverPoolStep, RefusesAnEntityWithNoMover)
{
    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId bare = ecs.CreateEntity();
    EXPECT_FALSE(pool.Step(ecs, bare, MotionRequest{}, { kFixedDt }));
    EXPECT_FALSE(pool.RestorePosition(ecs, bare, Vec3d(1.0f, 1.0f, 1.0f)));
}

// The defect that made every correction a no-op: a character's position lives
// inside its mover, and the transform is where the last sweep left a copy.
// Writing the copy is undone by the next sweep, which starts from where the
// mover still believes it is.
TEST(CharacterMoverPoolStep, RestoreIsWhereTheNextSweepStartsFrom)
{
    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);

    const EntityId player = SpawnCharacter(ecs, Vec3d(0.0f, 5.0f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());
    for (int index = 0; index < 120; ++index)
    {
        pool.Reconcile(ecs, ActivePartitions());
        StepLocomotion(ecs, player);
        pool.Drive(ecs, ActivePartitions(), kFixedDt);
    }

    const Vec3d moved(4.0f, ecs.TryGet<LocalTransform>(player)->Value.Position.Y,
                      0.0f);
    ASSERT_TRUE(pool.RestorePosition(ecs, player, moved));

    // A standing sweep must leave it where the restore put it.
    ecs.TryGet<MotionRequest>(player)->Velocity = Vec3d(0.0f, 0.0f, 0.0f);
    pool.Drive(ecs, ActivePartitions(), kFixedDt);
    EXPECT_NEAR(ecs.TryGet<LocalTransform>(player)->Value.Position.X, 4.0f, 1e-3f);

    // The negative control for the same claim: writing only the transform is
    // reverted by the sweep, because the mover was never told.
    ecs.TryGet<LocalTransform>(player)->Value.Position.X = -7.0f;
    pool.Drive(ecs, ActivePartitions(), kFixedDt);
    EXPECT_NEAR(ecs.TryGet<LocalTransform>(player)->Value.Position.X, 4.0f, 1e-3f)
        << "the transform-only write survived a sweep, so this test can no "
           "longer tell a real correction from a lost one";
}

TEST(CharacterMoverPool, ACharacterPlacedUnderAnotherEntityBecomesARootWhereItStands)
{
    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    if (!ecs.IsRegistered<Parent>())
        ecs.RegisterComponent<Parent>();
    CharacterMoverPool pool(physics);

    const EntityId placement = ecs.CreateEntity();
    Transform3f placed;
    placed.Position = Vec3d(10.0f, 0.0f, 0.0f);
    placed.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f);
    ecs.AddComponent<LocalTransform>(placement, LocalTransform{ placed });
    const EntityId character = SpawnCharacter(ecs, Vec3d(1.0f, 5.0f, 0.0f));
    ecs.AddComponent<Parent>(character, Parent{ placement });

    pool.Reconcile(ecs, ActivePartitions());
    EXPECT_FALSE(ecs.HasComponent<Parent>(character));
    const LocalTransform* rooted = ecs.TryGet<LocalTransform>(character);
    ASSERT_NE(rooted, nullptr);
    EXPECT_NEAR(rooted->Value.Position.X, 9.0f, 1e-4f);
    EXPECT_NEAR(rooted->Value.Position.Y, 5.0f, 1e-4f);
    EXPECT_NEAR(std::abs(rooted->Value.Rotation.Y), 1.0f, 1e-4f);

    ecs.TryGet<MotionRequest>(character)->Velocity = Vec3d(6.0f, 0.0f, 0.0f);
    ecs.SetResource(WorldGravity{ .Strength = 0.0f });
    pool.Drive(ecs, ActivePartitions(), kFixedDt);
    EXPECT_GT(ecs.TryGet<LocalTransform>(character)->Value.Position.X, 9.0f);
}

TEST(CharacterMoverPool, ACharactersBodyIsStruckByQueriesAndCollidesWithNothing)
{
    PhysicsWorld physics;
    AddStaticFloor(physics);

    World ecs;
    SetUpPhysics(ecs);
    CharacterMoverPool pool(physics);
    const EntityId character = SpawnCharacter(ecs, Vec3d(5.0f, 1.4f, 0.0f));
    pool.Reconcile(ecs, ActivePartitions());

    const PhysicsQueries queries(physics);
    const RaycastHit struck = queries.Raycast(Vec3d(0.0f, 1.4f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), 20.0f,
                                              PhysicsQueryFilter{});
    ASSERT_TRUE(struck.Hit);
    EXPECT_EQ(struck.Entity, character);
    EXPECT_NEAR(struck.Point.X, 5.0f - CharacterController{}.Radius, 0.05f);

    const RaycastHit passed = queries.Raycast(Vec3d(0.0f, 1.4f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), 20.0f,
                                              PhysicsQueryFilter{ .IncludeCharacters = false });
    EXPECT_FALSE(passed.Hit);

    BodyDesc dropped;
    dropped.Shape = CollisionShape::MakeSphere(0.2f);
    dropped.Position = Vec3d(5.0f, 4.0f, 0.0f);
    dropped.Motion = BodyMotion::Dynamic;
    dropped.Layer = CollisionLayer::Moving;
    const PhysicsBodyId ball = physics.AddBody(dropped);
    for (int index = 0; index < 120; ++index)
        physics.Step(kFixedDt);
    EXPECT_LT(physics.GetBodyTransform(ball).Position.Y, 1.0f) << "it fell through the character onto the floor";
}

namespace
{
// Two characters a metre apart on a floor, of which the first walks at the second.
struct TwoCharacters
{
    TwoCharacters()
        : Pool(Physics)
    {
        AddStaticFloor(Physics);
        SetUpPhysics(Entities);
        Walker = SpawnCharacter(Entities, Vec3d(-1.0f, 1.42f, 0.0f));
        Other = SpawnCharacter(Entities, Vec3d(0.0f, 1.42f, 0.0f));
        Pool.Reconcile(Entities, ActivePartitions());
    }

    void Tick()
    {
        for (const EntityId entity : { Walker, Other })
        {
            StepLocomotion(Entities, entity);
            MotionRequest& request = *Entities.TryGet<MotionRequest>(entity);
            request.Velocity.X = entity == Walker ? 3.0f : 0.0f;
        }
        Pool.Reconcile(Entities, ActivePartitions());
        Pool.Drive(Entities, ActivePartitions(), kFixedDt);
    }

    [[nodiscard]] Vec3d At(EntityId entity) const { return Entities.TryGet<LocalTransform>(entity)->Value.Position; }
    [[nodiscard]] Vec3d BodyAt(EntityId entity) const
    {
        return Physics.GetBodyTransform(Pool.BodyOf(Entities, entity)).Position;
    }

    PhysicsWorld Physics;
    World Entities;
    CharacterMoverPool Pool;
    EntityId Walker;
    EntityId Other;
};
} // namespace

TEST(CharacterMoverPool, OneWhoIsPlacedBySomethingElseIsInNobodysWay)
{
    for (const bool sits : { false, true })
    {
        TwoCharacters scene;
        if (sits)
            scene.Entities.AddComponent<CharacterMoverSuspended>(scene.Other);
        for (int tick = 0; tick < 60; ++tick)
            scene.Tick();
        EXPECT_NEAR(scene.At(scene.Walker).X, sits ? 2.0f : -0.6f, 0.06f) << sits;
        EXPECT_NEAR(scene.At(scene.Other).X, 0.0f, 0.001f) << sits;
    }
}

// As on a client, where another player is drawn where the authority has them.
TEST(CharacterMoverPool, OneMovedByAnotherMachineIsMetWhereThatMachineHasIt)
{
    TwoCharacters scene;
    scene.Entities.SetResource(SimulationAuthority{ .Authoritative = false });
    scene.Entities.SetResource(PredictedSimulation{ .Entity = scene.Walker });
    for (int tick = 0; tick < 60; ++tick)
    {
        const Vec3d told(2.0f, 1.42f, 0.05f * static_cast<float>(tick));
        scene.Entities.TryGet<LocalTransform>(scene.Other)->Value.Position = told;
        scene.Tick();
        EXPECT_EQ(scene.At(scene.Other), told) << "this machine moves it nowhere";
        const Vec3d overItsSkin(0.0f, CharacterController{}.SkinWidth, 0.0f);
        EXPECT_LT(Vec3d::Distance(scene.BodyAt(scene.Other), told + overItsSkin), 0.001f);
    }
    EXPECT_NEAR(scene.At(scene.Walker).X, 2.0f, 0.06f) << "nobody stands where it was first";

    // Sitting down and getting up there is nothing its mover is asked to do.
    scene.Entities.AddComponent<CharacterMoverSuspended>(scene.Other);
    scene.Tick();
    scene.Entities.RemoveComponent<CharacterMoverSuspended>(scene.Other);
    (void)scene.Pool.SetPosition(scene.Entities, scene.Walker, Vec3d(-1.0f, 1.42f, 0.0f));
    scene.Entities.TryGet<LocalTransform>(scene.Other)->Value.Position = Vec3d(0.0f, 1.42f, 0.0f);
    for (int tick = 0; tick < 60; ++tick)
        scene.Tick();
    EXPECT_NEAR(scene.At(scene.Walker).X, -0.6f, 0.06f) << "it is in the way again";
}
