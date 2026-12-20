// A body given another centre of mass than its shape's: everything else of it stays where it was
// (docs/physics/rigid-bodies.md, "Centre of mass").

#include "CarryScene.h"
#include "ContactScene.h"
#include "VehicleScene.h"

#include <gtest/gtest.h>

#include <numbers>

namespace
{
using namespace ContactScene;

constexpr Vec3d kOffset(0.2f, -0.3f, 0.1f);
const Quatf kTurn = Quatf::FromAxisAngle(Vec3d(1.0f, 2.0f, 0.5f).Normalized(), 1.1f);

BodyDesc Weighted(const Vec3d& position, const Vec3d& offset)
{
    BodyDesc desc = Crate(position);
    desc.Mass = 6.0f;
    desc.CenterOfMassOffset = offset;
    return desc;
}

void ExpectNear(const Vec3d& actual, const Vec3d& expected, float tolerance = 1e-4f)
{
    EXPECT_LT((actual - expected).Magnitude(), tolerance)
        << actual.X << ", " << actual.Y << ", " << actual.Z << " against " << expected.X << ", " << expected.Y
        << ", " << expected.Z;
}
} // namespace

TEST(BodyCenterOfMass, MovesWhereItBalancesAndNotWhereItIs)
{
    PhysicsWorld world(Weightless());
    const Vec3d at(3.0f, 2.0f, 1.0f);
    const PhysicsBodyId crate = world.AddBody(At(Weighted({}, Vec3d(0.0f, -0.3f, 0.0f)), { at, Quatf::Identity() }));
    const BodyMassProperties mass = world.GetMassProperties(crate);
    ExpectNear(mass.CenterOfMass, at + Vec3d(0.0f, -0.3f, 0.0f));
    ExpectNear(world.GetBodyTransform(crate).Position, at);
    EXPECT_NEAR(mass.Mass, 6.0f, 1e-4f);
    // A six-kilogram cube of a metre has an inertia of one, and six times the offset squared more about
    // an axis across the offset.
    EXPECT_NEAR(1.0f / mass.InverseInertia[0][0], 1.0f + 6.0f * 0.09f, 1e-3f);
    EXPECT_NEAR(1.0f / mass.InverseInertia[1][1], 1.0f, 1e-3f);

    const Aabb3d bounds = world.GetLocalBounds(crate);
    ExpectNear(bounds.Center(), Vec3d::Zero());
    const PhysicsBodyId turned = world.AddBody(At(Weighted({}, kOffset), { at, kTurn }));
    ExpectNear(world.GetMassProperties(turned).CenterOfMass, at + kTurn.RotateVector(kOffset));
}

TEST(BodyCenterOfMass, IsMeasuredFromTheShapesOwnCentre)
{
    PhysicsWorld world(Weightless());
    BodyDesc desc = Weighted(Vec3d::Zero(), kOffset);
    desc.Shape.Center = Vec3d(1.0f, 0.0f, 0.0f);
    ExpectNear(world.GetMassProperties(world.AddBody(desc)).CenterOfMass, Vec3d(1.0f, 0.0f, 0.0f) + kOffset);
}

TEST(BodyCenterOfMass, OnlyADynamicBodyHasOne)
{
    PhysicsWorld world;
    for (const BodyMotion motion : { BodyMotion::Static, BodyMotion::Kinematic })
    {
        BodyDesc desc = Weighted(Vec3d(1.0f, 2.0f, 3.0f), kOffset);
        desc.Motion = motion;
        const PhysicsBodyId body = world.AddBody(desc);
        ExpectNear(world.GetMassProperties(body).CenterOfMass, Vec3d(1.0f, 2.0f, 3.0f));
    }
}

TEST(BodyCenterOfMass, AnImpulseThereMovesItAndOneAtItsOriginAlsoTurnsIt)
{
    PhysicsWorld world(Weightless());
    const PhysicsBodyId crate = world.AddBody(Weighted(Vec3d::Zero(), Vec3d(0.0f, -0.3f, 0.0f)));
    world.ApplyImpulse(crate, Vec3d(6.0f, 0.0f, 0.0f));
    ExpectNear(world.GetLinearVelocity(crate), Vec3d(1.0f, 0.0f, 0.0f));
    ExpectNear(world.GetAngularVelocity(crate), Vec3d::Zero());
    world.ApplyImpulseAt(crate, Vec3d(6.0f, 0.0f, 0.0f), Vec3d::Zero());
    EXPECT_LT(world.GetAngularVelocity(crate).Z, -0.5f);
}

TEST(BodyCenterOfMass, ItRestsOnTheSameShape)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Weighted(Vec3d(0.0f, 1.5f, 0.0f), Vec3d(0.1f, -0.3f, 0.0f)));
    StepTimes(world, 240);
    ExpectNear(world.GetBodyTransform(crate).Position, Vec3d(0.0f, 0.5f, 0.0f), 0.03f);
    EXPECT_LT(AngleBetween(world.GetBodyTransform(crate).Rotation, Quatf::Identity()), 0.01f);
}

TEST(BodyCenterOfMass, ACrateHeavyAtOneSideFallsOffALedgeAnotherStaysOn)
{
    const auto stays = [](const Vec3d& offset) {
        PhysicsWorld world;
        (void)world.AddBody(Ground());
        // Its side at x = 50, and the crate's middle 0.2 m in from it.
        const PhysicsBodyId crate = world.AddBody(Weighted(Vec3d(49.8f, 0.51f, 0.0f), offset));
        StepTimes(world, 180);
        return Height(world, crate) > 0.0f;
    };
    EXPECT_TRUE(stays(Vec3d::Zero()));
    EXPECT_FALSE(stays(Vec3d(0.35f, 0.0f, 0.0f)));
}

TEST(BodyCenterOfMass, AFollowerPutOnItsTargetIsPutThereByItsOwnFrame)
{
    PhysicsWorld world(Weightless());
    const BodyTransform frame{ Vec3d(0.1f, 0.4f, -0.2f), Quatf::FromAxisAngle(Vec3d::Up(), 0.4f) };
    const PhysicsBodyId crate = world.AddBody(Weighted(Vec3d(0.0f, 5.0f, 0.0f), kOffset));
    DrivenPoseConstraintDesc desc;
    desc.Follower = crate;
    desc.FollowerLocalFrame = frame;
    const PhysicsConstraintId held = world.AddDrivenPoseConstraint(desc);
    const BodyTransform there{ Vec3d(20.0f, 3.0f, -7.0f), kTurn };
    const auto arrives = [&](bool teleported, int ticks) {
        for (int tick = 0; tick < ticks; ++tick)
        {
            world.SetDrivenPoseTarget(held, { .WorldFrame = there, .Teleported = teleported && tick == 0 });
            world.Step(kDt);
        }
        const BodyTransform now = Compose(world.GetBodyTransform(crate), frame);
        ExpectNear(now.Position, there.Position, 2e-3f);
        EXPECT_LT(AngleBetween(now.Rotation, there.Rotation), 2e-3f);
    };
    arrives(true, 1);
    arrives(false, 60);
}

// What the entity's scale does to its shape, it does to the offset.
TEST(BodyCenterOfMass, TheAuthoredOffsetTakesTheEntitysScale)
{
    AuthoredJointScene scene;
    const EntityId crate = scene.Solid(AuthoredJointScene::At(Vec3d(0.0f, 5.0f, 0.0f), kTurn, Vec3d(1.0f, 2.0f, 3.0f)),
                                       Vec3d(0.5f, 0.5f, 0.5f), BodyMotion::Dynamic);
    scene.Entities().TryGet<RigidBody>(crate)->CenterOfMassOffset = kOffset;
    scene.Tick();
    const BodyTransform pose = scene.PoseOf(crate);
    ExpectNear(scene.Simulation().GetMassProperties(scene.BodyOf(crate)).CenterOfMass,
               pose.Position + pose.Rotation.RotateVector(Vec3d(0.2f, -0.6f, 0.3f)));
}

TEST(BodyCenterOfMass, ATumblingCrateComesBackWithItsZoneAndCarriesOn)
{
    AuthoredJointScene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 40.0f, 0.0f));
    RigidBody& body = *scene.Entities().TryGet<RigidBody>(crate);
    body.CenterOfMassOffset = kOffset;
    body.AngularVelocity = Vec3d(3.0f, 1.0f, -2.0f);
    const PersistentEntityId id = scene.Ref(crate).Target;
    scene.Tick(30);

    AuthoredJointScene loaded;
    loaded.Load(scene.Save(AuthoredJointScene::kHere), AuthoredJointScene::kHere);
    const EntityId again = loaded.Find(id);
    EXPECT_EQ(loaded.Reader().TryGet<RigidBody>(again)->CenterOfMassOffset, kOffset);
    scene.Tick(60);
    loaded.Tick(60);
    ExpectNear(loaded.PoseOf(again).Position, scene.PoseOf(crate).Position, 1e-3f);
    EXPECT_LT(AngleBetween(loaded.PoseOf(again).Rotation, scene.PoseOf(crate).Rotation), 1e-3f);
}

TEST(BodyCenterOfMass, ACarriedCrateIsHeldByItsMiddleAllTheSame)
{
    CarryScene scene;
    scene.Carrier = scene.Character(Vec3d::Zero());
    scene.Body = scene.Box(Vec3d(0.0f, 0.26f, -1.6f), 5.0f);
    scene.Entities().TryGet<RigidBody>(scene.Body)->CenterOfMassOffset = Vec3d(0.1f, -0.2f, 0.0f);
    scene.Tick(2);
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(90);
    ASSERT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_LT(scene.Off(), 0.1f);
    EXPECT_GT(scene.PoseOf(scene.Body).Rotation.RotateVector(Vec3d::Up()).Y, 0.95f);
}

// Full lock at 70 km/h.
TEST(BodyCenterOfMass, ALowerOneKeepsACarOnItsWheels)
{
    const auto uprightness = [](float lowered) {
        using namespace VehicleScene;
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        BodyDesc chassis = Chassis(Vec3d(0.0f, kRideHeight, 0.0f));
        chassis.CenterOfMassOffset = Vec3d(0.0f, -lowered, 0.0f);
        const Car car = AddCar(world, chassis);
        for (int tick = 0; tick < 1800 && world.GetLinearVelocity(car.Chassis).Magnitude() < 70.0f / 3.6f; ++tick)
            Drive(world, car, { .Throttle = 1.0f }, 1);
        float least = 1.0f;
        for (int tick = 0; tick < 180; ++tick)
        {
            Drive(world, car, { .Steering = 1.0f, .Throttle = 0.5f }, 1);
            least = std::min(least, Pointing(world, car, Vec3d::Up()).Y);
        }
        return least;
    };
    EXPECT_LT(uprightness(0.0f), 0.0f) << "it rolls over";
    EXPECT_GT(uprightness(0.4f), 0.95f);
}
