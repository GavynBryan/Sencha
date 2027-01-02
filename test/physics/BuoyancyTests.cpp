// What fluid does to the bodies in it: docs/physics/fluid-volumes.md, "What it does to a body".

#include "../support/TurnedUps.h"
#include "AuthoredJointScene.h"
#include "LimbedBody.h"

#include <physics/CollisionShapeCache.h>
#include <physics/SensorOverlapSystem.h>
#include <physics/SensorOverlaps.h>
#include <physics/components/FluidVolume.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace
{
constexpr float kDepth = 4.0f;
// A floating body has nearly stopped bobbing when a test looks at it.
constexpr float kBob = 0.06f;

// Pools whose surface is at height zero, and the crates put in them. A crate is a metre each way.
class FloatScene : public AuthoredJointScene
{
public:
    EntityId Pool(const FluidVolume& fluid = {}, const Vec3d& centre = Vec3d::Zero(), float half = 10.0f)
    {
        (void)Solid(At(centre + Vec3d(0.0f, -kDepth - 0.5f, 0.0f)), Vec3d(half, 0.5f, half), std::nullopt);
        const EntityId pool = Place(At(centre + Vec3d(0.0f, -0.5f * kDepth, 0.0f)));
        Entities().AddComponent<Collider>(
            pool, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(half, 0.5f * kDepth, half)), .IsTrigger = true });
        Entities().AddComponent<FluidVolume>(pool, fluid);
        return pool;
    }

    EntityId Afloat(float buoyancy, const Vec3d& position)
    {
        const EntityId crate = Crate(position);
        Entities().TryGet<RigidBody>(crate)->Buoyancy = buoyancy;
        return crate;
    }

    void MoveBy(EntityId entity, const Vec3d& by)
    {
        Entities().TryGet<LocalTransform>(entity)->Value.Position += by;
        Entities().TryGet<WorldTransform>(entity)->Value.Position += by;
    }

    float HeightOf(EntityId entity) { return PoseOf(entity).Position.Y; }
    Vec3d VelocityOf(EntityId entity) { return Simulation().GetLinearVelocity(BodyOf(entity)); }
    bool Awake(EntityId entity) { return Simulation().IsBodyActive(BodyOf(entity)); }

private:
    void AfterStep(PhysicsContext& context) override { Sensors.Physics(context); }

    SensorOverlapSystem Sensors{ Step };
};

// Where the centre of a crate floats: the share of it under is one over its buoyancy.
constexpr float FloatingHeight(float buoyancy)
{
    return 0.5f - 1.0f / buoyancy;
}
} // namespace

TEST(Buoyancy, ABodyFloatsOrSinksByItsOwnBuoyancy)
{
    FloatScene scene;
    (void)scene.Pool();
    const EntityId floats = scene.Afloat(2.0f, Vec3d(-4.0f, -2.0f, 0.0f));
    const EntityId sinks = scene.Crate(Vec3d(4.0f, -2.0f, 0.0f));
    scene.Tick(1200);
    EXPECT_NEAR(scene.HeightOf(floats), FloatingHeight(2.0f), kBob);
    EXPECT_NEAR(scene.HeightOf(sinks), -kDepth + 0.5f, kBob) << "a body nobody thought about lies on the bottom";
    EXPECT_FALSE(scene.Awake(sinks)) << "and settles there";
}

TEST(Buoyancy, ABodyAsDenseAsTheFluidHangsWhereItStops)
{
    FloatScene scene;
    (void)scene.Pool();
    const EntityId crate = scene.Afloat(1.0f, Vec3d(0.0f, -2.0f, 0.0f));
    // It falls until the sensors have found it.
    scene.Tick(2);
    scene.Simulation().SetLinearVelocity(scene.BodyOf(crate), Vec3d::Zero());
    const float stopped = scene.HeightOf(crate);
    scene.Tick(300);
    EXPECT_NEAR(scene.HeightOf(crate), stopped, 1e-3f);
}

TEST(Buoyancy, ABodyGravityDoesNotPullIsNotLifted)
{
    FloatScene scene;
    (void)scene.Pool();
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -2.0f, 0.0f));
    scene.Entities().TryGet<RigidBody>(crate)->GravityScale = 0.0f;
    scene.Tick(300);
    EXPECT_NEAR(scene.HeightOf(crate), -2.0f, 1e-3f);
}

// Its weight and its lift grow together.
TEST(Buoyancy, HowHardGravityPullsItDoesNotChangeHowHighABodyFloats)
{
    for (const float scale : { 0.5f, 2.0f })
    {
        SCOPED_TRACE(scale);
        FloatScene scene;
        (void)scene.Pool();
        const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -1.0f, 0.0f));
        scene.Entities().TryGet<RigidBody>(crate)->GravityScale = scale;
        scene.Tick(1200);
        EXPECT_NEAR(scene.HeightOf(crate), FloatingHeight(2.0f), kBob);
    }
}

// The surface is the World's, and the lift is against the way the body falls: sideways, for one whose up is a wall's.
TEST(Buoyancy, OneThatFallsItsOwnWayIsLiftedAgainstThat)
{
    const struct { float Buoyancy; float Scale; float Fall; } crates[] = {
        { 1.0f, 1.0f, 0.0f }, { 0.8f, 1.0f, 0.2f }, { 1.5f, 1.0f, -0.5f }, { 0.8f, 2.0f, 0.4f }, { 0.8f, 0.0f, 0.0f },
        { 0.8f, -1.0f, -0.2f }, { 1.5f, -1.0f, 0.5f },
    };
    for (const auto& [buoyancy, scale, fall] : crates)
    {
        SCOPED_TRACE(std::to_string(buoyancy) + " at a scale of " + std::to_string(scale));
        FloatScene scene;
        (void)scene.Pool(FluidVolume{ .LinearDrag = 0.0f, .AngularDrag = 0.0f });
        const EntityId crate = scene.Afloat(buoyancy, Vec3d(0.0f, -2.0f, 0.0f));
        scene.Entities().TryGet<RigidBody>(crate)->GravityScale = scale;
        scene.Entities().AddComponent<GravityFrame>(crate, GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f)));
        // It falls until the sensors have found it.
        scene.Tick(2);
        scene.Simulation().SetLinearVelocity(scene.BodyOf(crate), Vec3d::Zero());
        scene.Tick(30);
        const Vec3d expected(9.81f * fall * 30.0f * FloatScene::kDt, 0.0f, 0.0f);
        EXPECT_LT((scene.VelocityOf(crate) - expected).Magnitude(), 0.02f);
    }
}

TEST(Buoyancy, AThingThatIsHeavierThanWaterFloatsInADenserFluid)
{
    FloatScene scene;
    (void)scene.Pool(FluidVolume{ .DensityScale = 2.5f });
    const EntityId crate = scene.Afloat(0.8f, Vec3d(0.0f, -2.0f, 0.0f));
    scene.Tick(1200);
    EXPECT_NEAR(scene.HeightOf(crate), FloatingHeight(2.0f), kBob);
}

TEST(Buoyancy, AFloatingSlabOnItsEdgeTurnsFlat)
{
    FloatScene scene;
    (void)scene.Pool();
    const Quatf onEdge = Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(70.0f));
    const EntityId slab =
        scene.Solid(FloatScene::At(Vec3d(0.0f, -0.5f, 0.0f), onEdge), Vec3d(1.0f, 0.2f, 1.0f), BodyMotion::Dynamic);
    scene.Entities().TryGet<RigidBody>(slab)->Buoyancy = 2.0f;
    scene.Tick(1200);
    const Vec3d up = scene.PoseOf(slab).Rotation.RotateVector(Vec3d::Up());
    EXPECT_GT(up.Y, 0.99f);
}

TEST(Buoyancy, ABodyFloatsWithItsHeavySideDown)
{
    FloatScene scene;
    (void)scene.Pool();
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -0.5f, 0.0f));
    scene.Entities().TryGet<RigidBody>(crate)->CenterOfMassOffset = Vec3d(0.3f, 0.0f, 0.0f);
    scene.Tick(1200);
    EXPECT_LT(scene.PoseOf(crate).Rotation.RotateVector(Vec3d::Right()).Y, -0.9f);
    EXPECT_NEAR(scene.HeightOf(crate), FloatingHeight(2.0f), 0.1f) << "and as much of it under as of any other";
}

TEST(Buoyancy, ACurrentCarriesABodyThatWasStill)
{
    FloatScene scene;
    (void)scene.Pool(FluidVolume{ .Flow = Vec3d(1.5f, 0.0f, 0.0f) });
    const EntityId still = scene.Afloat(1.0f, Vec3d(-6.0f, -2.0f, 0.0f));
    scene.Tick(300);
    EXPECT_GT(scene.VelocityOf(still).X, 0.75f);
    EXPECT_LE(scene.VelocityOf(still).X, 1.5f) << "and never faster than itself";
}

// Two volumes sharing a surface are one pool: a body across the seam floats as it would in either.
TEST(Buoyancy, ABodyInTwoVolumesIsLiftedOnce)
{
    FloatScene scene;
    (void)scene.Pool({}, Vec3d(-5.0f, 0.0f, 0.0f), 5.0f);
    (void)scene.Pool({}, Vec3d(5.0f, 0.0f, 0.0f), 5.0f);
    const EntityId across = scene.Afloat(2.0f, Vec3d(0.0f, -1.0f, 0.0f));
    scene.Tick(1200);
    EXPECT_NEAR(scene.HeightOf(across), FloatingHeight(2.0f), kBob);
}

// A low volume inside a higher one: where the water stands is the higher surface.
TEST(Buoyancy, WhereSurfacesDifferABodyFloatsOnTheHigher)
{
    FloatScene scene;
    (void)scene.Pool({}, Vec3d(0.0f, -1.5f, 0.0f), 5.0f);
    (void)scene.Pool();
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -1.0f, 0.0f));
    scene.Tick(1200);
    EXPECT_NEAR(scene.HeightOf(crate), FloatingHeight(2.0f), kBob);
}

TEST(Buoyancy, EachDragSlowsItsOwnMotion)
{
    const auto afterASecond = [](const FluidVolume& fluid) {
        FloatScene scene;
        (void)scene.Pool(fluid);
        const EntityId crate = scene.Afloat(1.0f, Vec3d(0.0f, -2.0f, 0.0f));
        scene.Tick(2);
        scene.Simulation().SetLinearVelocity(scene.BodyOf(crate), Vec3d(2.0f, 0.0f, 0.0f));
        scene.Simulation().SetAngularVelocity(scene.BodyOf(crate), Vec3d(0.0f, 2.0f, 0.0f));
        scene.Tick(60);
        return std::pair(scene.VelocityOf(crate).X, scene.Simulation().GetAngularVelocity(scene.BodyOf(crate)).Y);
    };
    const auto [slowed, spinning] = afterASecond({ .LinearDrag = 1.0f, .AngularDrag = 0.0f });
    EXPECT_LT(slowed, 1.2f);
    EXPECT_NEAR(spinning, 2.0f, 1e-2f);
    const auto [moving, stilled] = afterASecond({ .LinearDrag = 0.0f, .AngularDrag = 0.5f });
    EXPECT_NEAR(moving, 2.0f, 1e-2f);
    EXPECT_LT(stilled, 1.2f);
}

TEST(Buoyancy, AKinematicBodyIsNotMoved)
{
    FloatScene scene;
    (void)scene.Pool(FluidVolume{ .Flow = Vec3d(3.0f, 0.0f, 0.0f) });
    const EntityId lift = scene.Solid(FloatScene::At(Vec3d(0.0f, -2.0f, 0.0f)), Vec3d::One(), BodyMotion::Kinematic);
    scene.Entities().TryGet<RigidBody>(lift)->Buoyancy = 3.0f;
    scene.Tick(60);
    EXPECT_EQ(scene.PoseOf(lift).Position, Vec3d(0.0f, -2.0f, 0.0f));
}

TEST(Buoyancy, ABodyAuthoredAsleepUnderTheSurfaceWaitsForATouch)
{
    FloatScene scene;
    (void)scene.Pool();
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -2.0f, 0.0f));
    scene.Entities().TryGet<RigidBody>(crate)->Asleep = true;
    scene.Tick(60);
    EXPECT_FALSE(scene.Awake(crate));
    EXPECT_EQ(scene.HeightOf(crate), -2.0f);

    scene.Simulation().WakeBody(scene.BodyOf(crate));
    scene.Tick(300);
    EXPECT_GT(scene.HeightOf(crate), -0.5f);
}

TEST(Buoyancy, AFloatingBodyFallsAsleepAndFollowsTheSurfaceWhenItMoves)
{
    FloatScene scene;
    const EntityId pool = scene.Pool();
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -0.2f, 0.0f));
    scene.Tick(1800);
    ASSERT_FALSE(scene.Awake(crate)) << "still bobbing at " << scene.VelocityOf(crate).Y;

    scene.MoveBy(pool, Vec3d(0.0f, 1.0f, 0.0f));
    scene.Tick(1200);
    EXPECT_NEAR(scene.HeightOf(crate), 1.0f + FloatingHeight(2.0f), kBob) << "it rises with the fluid";

    scene.MoveBy(pool, Vec3d(0.0f, -2.0f, 0.0f));
    scene.Tick(1200);
    EXPECT_NEAR(scene.HeightOf(crate), -1.0f + FloatingHeight(2.0f), kBob) << "and comes down with it";
}

TEST(Buoyancy, ABodyAsleepOnFluidFallsWhenTheFluidIsGone)
{
    FloatScene scene;
    const EntityId pool = scene.Pool();
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -0.2f, 0.0f));
    scene.Tick(1800);
    ASSERT_FALSE(scene.Awake(crate));
    scene.Entities().RemoveComponent<FluidVolume>(pool);
    scene.Tick(300);
    EXPECT_NEAR(scene.HeightOf(crate), -kDepth + 0.5f, kBob);
}

// Each machine has its own debris, so a sensor that told of it would tell each something else.
TEST(Buoyancy, DebrisFloatsAndNoOtherSensorTellsOfIt)
{
    FloatScene scene;
    const EntityId pool = scene.Pool();
    const EntityId sensor = scene.Place(FloatScene::At(Vec3d::Zero()));
    scene.Entities().AddComponent<Collider>(
        sensor, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(10.0f, 4.0f, 10.0f)), .IsTrigger = true });
    const EntityId debris = scene.Afloat(2.0f, Vec3d(-4.0f, -2.0f, 0.0f));
    scene.Entities().TryGet<RigidBody>(debris)->SimulatedBy = BodySimulator::EachMachine;
    const EntityId crate = scene.Afloat(2.0f, Vec3d(4.0f, -2.0f, 0.0f));
    scene.Tick(1200);
    EXPECT_NEAR(scene.HeightOf(debris), FloatingHeight(2.0f), kBob);

    const SensorOverlaps& overlaps = *scene.Reader().TryGetResource<SensorOverlaps>();
    const auto tellsOf = [&](EntityId told, EntityId occupant) {
        return std::ranges::find(overlaps.Pairs(), SensorPair{ told, occupant }) != overlaps.Pairs().end();
    };
    EXPECT_TRUE(tellsOf(sensor, crate));
    EXPECT_FALSE(tellsOf(sensor, debris));
    EXPECT_TRUE(tellsOf(pool, debris));
}

TEST(Buoyancy, AFloatHoldsUpWhatIsJoinedToIt)
{
    FloatScene scene;
    (void)scene.Pool();
    const EntityId raft = scene.Afloat(4.0f, Vec3d(0.0f, 0.0f, 0.0f));
    const EntityId anchor = scene.Afloat(0.5f, Vec3d(0.0f, -1.5f, 0.0f));
    (void)scene.Join(PhysicsJoint{ .Kind = JointKind::Ball, .A = scene.Named(raft), .B = scene.Named(anchor) },
                     FloatScene::At(Vec3d(0.0f, -0.75f, 0.0f)));
    scene.Tick(1200);
    // The anchor is wholly under and gets half its weight back, so the raft lifts a body and a half: three eighths of it.
    EXPECT_NEAR(scene.HeightOf(raft), 0.5f - 0.375f, kBob);
    EXPECT_NEAR(scene.HeightOf(raft) - scene.HeightOf(anchor), 1.5f, kBob);
}

// The backend cannot measure how much of a surface with no inside is under.
TEST(Buoyancy, ATriangleMeshIsNotLifted)
{
    CollisionShapeCache shapes;
    PhysicsWorld world;
    world.SetShapeCache(&shapes);
    const std::vector<Vec3d> triangle = { Vec3d(0.0f, 0.0f, 1.0f), Vec3d(1.0f, 0.0f, -1.0f), Vec3d(-1.0f, 0.0f, -1.0f) };
    BodyDesc desc;
    desc.MeshShape = shapes.BuildMesh(triangle).Shape;
    desc.Motion = BodyMotion::Dynamic;
    desc.Position = Vec3d(0.0f, -2.0f, 0.0f);
    const PhysicsBodyId sheet = world.AddBody(desc);
    ASSERT_TRUE(world.IsBodyActive(sheet));
    world.ApplyBuoyancy(sheet, FluidMedium{ .LinearDrag = 1.0f }, 2.0f, FloatScene::kDt);
    EXPECT_EQ(world.GetLinearVelocity(sheet), Vec3d::Zero());
}

// The limbs take the fluid from their entity; they have no components of their own.
TEST(Buoyancy, AGroupFloatsAsItsEntityDoes)
{
    FloatScene scene;
    (void)scene.Pool();
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -2.0f, 0.0f));
    scene.Tick();
    const std::array limbs{ Limb{ .At = Vec3d(1.4f, 0.0f, 0.0f), .Half = Vec3d(0.5f, 0.5f, 0.5f), .Mass = 1000.0f },
                            Limb{ .At = Vec3d(-1.4f, 0.0f, 0.0f), .Half = Vec3d(0.5f, 0.5f, 0.5f), .Mass = 1000.0f } };
    const LimbedBody made = GiveLimbs(scene.Simulation(), scene.BodyOf(crate), limbs);
    scene.Tick(1200);
    for (const PhysicsBodyId body : made.All())
        EXPECT_NEAR(scene.Simulation().GetBodyTransform(body).Position.Y, FloatingHeight(2.0f), kBob);
}

TEST(Buoyancy, AGroupOfAnEntityWithNoRigidBodyFloatsByItsOwnBuoyancy)
{
    for (const float buoyancy : { 1.0f, 2.0f })
    {
        SCOPED_TRACE(buoyancy);
        FloatScene scene;
        (void)scene.Pool();
        scene.Tick();
        const EntityId entity = scene.Place(FloatScene::At(Vec3d(0.0f, -2.0f, 0.0f)));
        const PhysicsBodyId body = scene.Simulation().AddBody(
            LooseBox(Vec3d(0.5f, 0.5f, 0.5f), Vec3d(0.0f, -2.0f, 0.0f), 1000.0f, PackEntity(entity)));
        ASSERT_TRUE(scene.Simulation().GroupBodies({ .Leader = body, .Buoyancy = buoyancy }));
        scene.Entities().AddComponent<PhysicsBodyLink>(entity, { body });
        scene.Tick(2);
        scene.Simulation().SetLinearVelocity(body, Vec3d::Zero());
        scene.Tick(1200);
        EXPECT_NEAR(scene.Simulation().GetBodyTransform(body).Position.Y, buoyancy == 1.0f ? -2.0f : FloatingHeight(2.0f), kBob);
    }
}

// Water is wherever its surface is above one, so only its volume says where it ends.
TEST(Buoyancy, OneOfAGroupThatHangsBesideThePoolIsNotLifted)
{
    FloatScene scene;
    (void)scene.Pool({}, Vec3d::Zero(), 2.0f);
    const EntityId crate = scene.Afloat(2.0f, Vec3d(0.0f, -1.0f, 0.0f));
    scene.Tick();
    const std::array limbs{ Limb{ .At = Vec3d(4.0f, 0.0f, 0.0f) } };
    const LimbedBody made = GiveLimbs(scene.Simulation(), scene.BodyOf(crate), limbs, false);
    PhysicsWorld& simulation = scene.Simulation();
    for (const PhysicsConstraintId joint : made.Made)
        simulation.RemoveConstraint(joint);
    ASSERT_TRUE(simulation.GroupBodies({ .Leader = made.Body, .Others = made.Limbs }));
    simulation.SetLinearVelocity(made.Limbs[0], Vec3d::Zero());
    scene.Tick(20);
    EXPECT_NEAR(simulation.GetLinearVelocity(made.Limbs[0]).Y, -9.81f * 20.0f * FloatScene::kDt, 0.05f);
    EXPECT_GT(scene.VelocityOf(crate).Y, 0.1f);
}
