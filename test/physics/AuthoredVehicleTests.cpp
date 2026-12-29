// A Vehicle, what makes it, remakes it and drives it, and what a save and a zone that returns keep of it
// (docs/physics/vehicles.md, "Authoring one").

#include "../support/TurnedUps.h"
#include "AuthoredVehicleScene.h"
#include "BodyTrace.h"
#include "VehicleScene.h"
#include "VerbRefused.h"

#include <core/hash/Fnv1a.h>
#include <physics/VehicleVerbs.h>
#include <world/transform/PresentationPose.h>

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <utility>

namespace
{
using Scene = AuthoredVehicleScene;

class AuthoredVehicleOf : public testing::TestWithParam<std::string_view>
{
protected:
    static constexpr int kMidDrive = 140;

    // A course of every control, from `fromTick` of it on.
    static void Drive(Scene& scene, EntityId vehicle, int fromTick, int ticks)
    {
        for (int tick = fromTick; tick < fromTick + ticks; ++tick)
        {
            scene.Steer(vehicle, VehicleScene::Course(tick));
            scene.Tick();
        }
    }
    static std::uint64_t TraceOf(Scene& scene, EntityId vehicle, int fromTick, int ticks)
    {
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = fromTick; tick < fromTick + ticks; ++tick)
        {
            Drive(scene, vehicle, tick, 1);
            const PhysicsBodyId body = scene.BodyOf(vehicle);
            HashBodies(hash, scene.Simulation(), std::span(&body, 1));
        }
        return hash;
    }
};
INSTANTIATE_TEST_SUITE_P(Either, AuthoredVehicleOf, testing::Values(Scene::kCar, Scene::kTank),
                         [](const auto& of) { return of.param == Scene::kCar ? "Car" : "Tank"; });
} // namespace

TEST(AuthoredVehicle, BringsItsControlsAndItsState)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    EXPECT_TRUE(scene.Reader().HasComponent<VehicleControls>(car));
    ASSERT_TRUE(scene.Reader().HasComponent<VehicleState>(car));
    EXPECT_FALSE(scene.StateOf(car).Known);
    scene.Tick();
    EXPECT_TRUE(scene.IsDriven(car));
    EXPECT_TRUE(scene.StateOf(car).Known);
    EXPECT_FALSE(scene.Reader().HasComponent<VehicleState>(scene.Floor));
}

TEST_P(AuthoredVehicleOf, DrivesByItsComponentAsTheFacadeDoes)
{
    Scene scene;
    const EntityId vehicle = scene.Drivable(GetParam());
    const BodyTransform facade = [&] {
        PhysicsWorld world;
        (void)world.AddBody(VehicleScene::Plain());
        world.Step(Scene::kDt);
        const VehicleScene::Car made = GetParam() == Scene::kCar ? VehicleScene::AddCar(world)
                                                                 : VehicleScene::AddTank(world);
        for (int tick = 0; tick < 200; ++tick)
            VehicleScene::Drive(world, made, VehicleScene::Course(tick), 1);
        return world.GetBodyTransform(made.Chassis);
    }();
    Drive(scene, vehicle, 0, 200);
    EXPECT_LT((scene.PoseOf(vehicle).Position - facade.Position).Magnitude(), 0.02f);
    EXPECT_GT(scene.PoseOf(vehicle).Position.Dot(Vec3d::Forward()), 5.0f);
}

TEST_P(AuthoredVehicleOf, ASaveMidDriveDrivesOnToTheLastBit)
{
    Scene scene;
    const EntityId vehicle = scene.Drivable(GetParam());
    Drive(scene, vehicle, 0, kMidDrive);
    const PersistentEntityId id = scene.Ref(vehicle).Target;

    Scene loaded;
    loaded.Entities().DestroyEntity(loaded.Floor);
    loaded.Load(scene.Save(Scene::kHere), Scene::kHere);
    const EntityId again = loaded.Find(id);
    EXPECT_EQ(loaded.StateOf(again), scene.StateOf(vehicle));
    EXPECT_EQ(TraceOf(loaded, again, kMidDrive, 120), TraceOf(scene, vehicle, kMidDrive, 120));
}

// Its body is saved by its origin, which is rounded where its centre of mass is elsewhere.
TEST(AuthoredVehicle, ALoweredOneDrivesOnFromASaveWithinMillimetres)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    scene.Entities().TryGet<RigidBody>(car)->CenterOfMassOffset = Vec3d(0.0f, -0.4f, 0.0f);
    scene.Steer(car, { .Steering = 0.3f, .Throttle = 1.0f });
    scene.Tick(120);
    const PersistentEntityId id = scene.Ref(car).Target;
    Scene loaded;
    loaded.Entities().DestroyEntity(loaded.Floor);
    loaded.Load(scene.Save(Scene::kHere), Scene::kHere);
    const EntityId again = loaded.Find(id);
    scene.Tick(120);
    loaded.Tick(120);
    EXPECT_LT((loaded.PoseOf(again).Position - scene.PoseOf(car).Position).Magnitude(), 0.002f);
}

TEST_P(AuthoredVehicleOf, DrivesOnWhenItsZoneReturns)
{
    Scene scene;
    Scene undisturbed;
    const EntityId vehicle = scene.Drivable(GetParam(), Vec3d(0.0f, Scene::kRide, 0.0f), Scene::kNextRoom);
    const EntityId other = undisturbed.Drivable(GetParam());
    Drive(scene, vehicle, 0, kMidDrive);
    Drive(undisturbed, other, 0, kMidDrive);
    scene.Sleep(Scene::kNextRoom);
    EXPECT_FALSE(scene.IsDriven(vehicle));
    scene.Tick(30);
    EXPECT_EQ(scene.Simulation().ConstraintCount(), 0u);
    scene.Wake(Scene::kNextRoom);
    EXPECT_EQ(TraceOf(scene, vehicle, kMidDrive, 120), TraceOf(undisturbed, other, kMidDrive, 120));
}

TEST_P(AuthoredVehicleOf, TwoInEachOthersWayTraceTheSameTwice)
{
    const auto trace = [] {
        Scene scene;
        const EntityId left = scene.Drivable(GetParam());
        const EntityId right = scene.Drivable(GetParam(), Vec3d(2.2f, Scene::kRide, 0.0f));
        scene.Steer(left, { .Throttle = 0.7f });
        scene.Steer(right, { .Steering = -0.2f, .Throttle = 1.0f });
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 240; ++tick)
        {
            scene.Tick();
            const PhysicsBodyId bodies[] = { scene.BodyOf(left), scene.BodyOf(right) };
            HashBodies(hash, scene.Simulation(), bodies);
        }
        return hash;
    };
    EXPECT_EQ(trace(), trace());
}

TEST(AuthoredVehicle, IsMadeAgainWhenItsDefinitionChangesAndGoesOnAsItWas)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    scene.Steer(car, { .Throttle = 1.0f });
    scene.Tick(120);
    const PhysicsConstraintId before = scene.Vehicles().ConstraintOf(car);
    const float turning = scene.StateOf(car).Last.Wheels[2].Spin;
    ASSERT_GT(turning, 10.0f);
    scene.Redefine(Scene::kCar, R"({ "wheeled": { "axles": [
        { "forward": 1.4, "height": -0.2, "spacing": 1.6, "brake": 900 },
        { "forward": -1.4, "height": -0.2, "spacing": 1.6, "drive": { "ratio": 3 } } ] } })");
    scene.Tick();
    EXPECT_FALSE(scene.Simulation().IsConstraintValid(before));
    EXPECT_TRUE(scene.IsDriven(car));
    EXPECT_NEAR(scene.StateOf(car).Last.Wheels[2].Spin, turning, 3.0f) << "its wheels go on turning";
    EXPECT_EQ(scene.Lines.Count("starts afresh"), 0u);
}

// Two that push the same raft about, where it shows which of them is solved first.
TEST(AuthoredVehicle, OneMadeAgainKeepsItsPlaceInTheOrder)
{
    const auto trace = [](bool again) {
        Scene scene;
        scene.Define("asset://vehicles/other.sdata", kCarData);
        const EntityId raft = scene.Solid(Scene::At(Vec3d(0.0f, 0.1f, 0.0f)), Vec3d(2.0f, 0.1f, 6.0f),
                                          BodyMotion::Dynamic);
        const EntityId cars[] = { scene.Drivable("asset://vehicles/other.sdata", Vec3d(0.0f, 1.1f, -3.0f)),
                                  scene.Drivable(Scene::kCar, Vec3d(0.0f, 1.1f, 3.0f)) };
        scene.Steer(cars[0], { .Steering = 0.2f, .Throttle = 1.0f });
        scene.Steer(cars[1], { .Steering = -0.1f, .Throttle = -0.5f });
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 180; ++tick)
        {
            if (again && tick == 30)
                scene.Redefine("asset://vehicles/other.sdata", kCarData);
            scene.Tick();
            const PhysicsBodyId bodies[] = { scene.BodyOf(raft), scene.BodyOf(cars[0]), scene.BodyOf(cars[1]) };
            HashBodies(hash, scene.Simulation(), bodies);
        }
        return hash;
    };
    EXPECT_EQ(trace(true), trace(false));
}

TEST(AuthoredVehicle, OneThatCannotGoOnAsItWasStartsAfreshAndSaysSoOnce)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    scene.Steer(car, { .Throttle = 1.0f });
    for (int tick = 0; tick < 600 && scene.StateOf(car).Last.Gear < 2; ++tick)
        scene.Tick();
    ASSERT_GE(scene.StateOf(car).Last.Gear, 2);
    scene.Redefine(Scene::kCar, R"({ "wheeled": { "gears": { "forward": [3] }, "axles": [
        { "forward": 1.4, "height": -0.2, "spacing": 1.6 },
        { "forward": -1.4, "height": -0.2, "spacing": 1.6, "drive": {} } ] } })");
    scene.Tick(30);
    EXPECT_TRUE(scene.IsDriven(car));
    EXPECT_LE(scene.StateOf(car).Last.Gear, 1);
    EXPECT_EQ(scene.Lines.Count("starts afresh"), 1u);
    EXPECT_EQ(scene.Lines.Count(PersistentEntityIdToString(scene.Ref(car).Target)), 1u);
}

TEST(AuthoredVehicle, WhatCannotBeOneIsRefusedOnceWithTheReason)
{
    Scene scene;
    const EntityId bare = scene.Place(Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    scene.Entities().AddComponent<Vehicle>(bare, Vehicle{ scene.Content.DataAssets.Find(Scene::kCar) });
    const EntityId undefined = scene.Solid(Scene::At(Vec3d(9.0f, 5.0f, 0.0f)), Vec3d::One(), BodyMotion::Dynamic);
    scene.Entities().AddComponent<Vehicle>(undefined, Vehicle{});
    scene.Tick(5);
    EXPECT_EQ(scene.Vehicles().FaultOf(bare), VehicleFault::Chassis);
    EXPECT_EQ(scene.Vehicles().FaultOf(undefined), VehicleFault::Definition);
    EXPECT_EQ(scene.Lines.Count("is not made"), 2u);

    scene.Entities().AddComponent<Collider>(bare, Collider{ CollisionShape::MakeBox(Vec3d(0.9f, 0.3f, 2.0f)) });
    scene.Entities().AddComponent<RigidBody>(bare, RigidBody{ .Mass = 1500.0f });
    scene.Tick();
    EXPECT_TRUE(scene.IsDriven(bare)) << "once it has one";
    EXPECT_EQ(scene.Vehicles().FaultOf(bare), VehicleFault::None);
}

TEST(AuthoredVehicle, AWheelNoVehicleHasIsToldOnce)
{
    Scene scene;
    const EntityId crate = scene.Solid(Scene::At(Vec3d(9.0f, 5.0f, 0.0f)), Vec3d::One(), BodyMotion::Dynamic);
    (void)scene.WheelOf(crate, 0);
    scene.Tick(5);
    EXPECT_EQ(scene.Lines.Count("is not drawn"), 1u) << "though there is no vehicle at all";

    const EntityId car = scene.Drivable();
    (void)scene.WheelOf(car, 3);
    (void)scene.WheelOf(car, 4);
    scene.Tick(5);
    EXPECT_EQ(scene.Lines.Count("is not drawn"), 2u);
    EXPECT_EQ(scene.Lines.Count("Wheel 4 of"), 1u);
}

TEST(AuthoredVehicle, GoesWithItsComponentAndLeavesTheBody)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    scene.Tick(30);
    ASSERT_TRUE(scene.IsDriven(car));
    scene.Entities().RemoveComponent<Vehicle>(car);
    scene.Tick();
    EXPECT_EQ(scene.Simulation().ConstraintCount(), 0u);
    EXPECT_TRUE(scene.BodyOf(car).IsValid());
}

// Wheels meet what the chassis meets, and a joint's ends pass through each other unless it says otherwise.
TEST(AuthoredVehicle, OnesWheelsStandOnWhatItIsJointedToOnlyWhereTheEndsCollide)
{
    for (const bool endsCollide : { false, true })
    {
        Scene scene;
        const EntityId bed = scene.Solid(Scene::At(Vec3d(0.0f, 2.0f, 0.0f)), Vec3d(1.5f, 0.1f, 3.0f),
                                         BodyMotion::Kinematic);
        const EntityId car = scene.Drivable(Scene::kCar, Vec3d(0.0f, 2.1f + Scene::kRide, 0.0f));
        const PhysicsJoint strap{ .Kind = JointKind::Fixed,
                                  .A = scene.Named(car),
                                  .B = scene.Named(bed),
                                  .EndsCollide = endsCollide };
        (void)scene.Join(strap, Scene::At(Vec3d(0.0f, 2.1f, 0.0f)));
        scene.Tick(60);
        EXPECT_NEAR(scene.PoseOf(car).Position.Y, 2.1f + Scene::kRide, 0.02f) << "held either way";
        const VehicleReading reading = *scene.Vehicles().Read(car);
        for (std::size_t wheel = 0; wheel < reading.WheelCount; ++wheel)
            EXPECT_EQ(reading.Wheels[wheel].GroundEntity, endsCollide ? bed : EntityId{});
    }
}

TEST(AuthoredVehicle, AParkedOneSleepsAndIsNotWrittenAndItsControlsWakeIt)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    scene.Steer(car, { .Handbrake = 1.0f });
    scene.Tick(300);
    ASSERT_FALSE(scene.Simulation().IsBodyActive(scene.BodyOf(car)));
    const SavedVehicleState kept = scene.StateOf(car).Last;
    EXPECT_EQ(kept.EngineRpm, VehicleEngineDesc{}.MinRpm);
    EXPECT_NEAR(kept.Wheels[0].Spin, 0.0f, 0.01f);
    scene.Entities().TryGet<VehicleState>(car)->Last.EngineRpm = 1.0f;
    scene.Tick(5);
    EXPECT_EQ(scene.StateOf(car).Last.EngineRpm, 1.0f);
    scene.Steer(car, { .Throttle = 1.0f });
    scene.Tick(60);
    EXPECT_GT(scene.PoseOf(car).Position.Dot(Vec3d::Forward()), 0.5f);
}

TEST(AuthoredVehicle, AWheelIsDrawnWhereTheStepLeftIt)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    const EntityId front = scene.WheelOf(car, 1);
    const EntityId none = scene.WheelOf(car, 7);
    scene.Steer(car, { .Steering = 1.0f, .Throttle = 0.5f });
    scene.Tick(60);
    const VehicleReading reading = *scene.Vehicles().Read(car);
    const Transform3f& drawn = scene.Reader().TryGet<LocalTransform>(front)->Value;
    EXPECT_LT((drawn.Position - reading.Wheels[1].Pose.Position).Magnitude(), 1e-5f);
    EXPECT_TRUE(drawn.Rotation.NearlyEquals(reading.Wheels[1].Pose.Rotation, 1e-5f));
    EXPECT_GT(drawn.Position.X, 0.7f) << "the front right one";
    EXPECT_TRUE(scene.Reader().HasComponent<WorldTransformHistory>(front));
    EXPECT_EQ(scene.Reader().TryGet<LocalTransform>(none)->Value, Transform3f::Identity()) << "there is no such wheel";
    EXPECT_FALSE(scene.Reader().HasComponent<WorldTransformHistory>(none));
}

// The definition is in metres, so a scaled car's wheels are where they were, and its own children are not.
TEST(AuthoredVehicle, AScaledOnesWheelsAreDrawnWhereTheyTouch)
{
    Scene scene;
    const EntityId car = scene.Drivable(Scene::kCar, Scene::At(Vec3d(0.0f, Scene::kRide, 0.0f), Quatf::Identity(),
                                                               Vec3d(1.0f, 0.5f, 2.0f)));
    const EntityId wheel = scene.WheelOf(car, 0);
    scene.Tick(60);
    PropagateTransforms(scene.Entities(), scene.Active, TransformPropagationDomain::Simulation);
    const VehicleReading reading = *scene.Vehicles().Read(car);
    const Vec3d at = scene.PointOf(car, reading.Wheels[0].Pose.Position);
    EXPECT_LT((scene.Reader().TryGet<WorldTransform>(wheel)->Value.Position - at).Magnitude(), 1e-3f);
}

// Half way between two ticks it is half way between its poses, not on the newer one.
TEST(AuthoredVehicle, AWheelIsDrawnBetweenTicks)
{
    Scene scene;
    const EntityId car = scene.Drivable(Scene::kCar, Vec3d(0.0f, 2.0f, 0.0f));
    const EntityId wheel = scene.WheelOf(car, 0);
    scene.Entities().AddComponent<WorldTransformHistory>(car, WorldTransformHistory{});
    const auto tick = [&] {
        scene.Tick();
        PropagateTransforms(scene.Entities(), scene.Active, TransformPropagationDomain::Simulation);
        CaptureWorldTransformHistory(scene.Entities(), scene.Active, false);
        return scene.Reader().TryGet<WorldTransform>(wheel)->Value;
    };
    Vec3d before;
    Transform3f now;
    for (int ticks = 0; ticks < 34; ++ticks) // while its springs take the landing
    {
        before = now.Position;
        now = tick();
    }
    ASSERT_GT((now.Position - before).Magnitude(), 1e-3f);
    const Transform3f drawn = ResolvePresentationPose(*scene.Reader().TryGet<WorldTransformHistory>(wheel), 0.5);
    EXPECT_LT((drawn.Position - (before + now.Position) * 0.5f).Magnitude(), 1e-5f);
}

TEST(AuthoredVehicle, AnswersHowItIsGoing)
{
    Scene scene;
    const EntityId car = scene.Drivable();
    const VehicleOperations vehicles(scene.Reader(), scene.Vehicles(), scene.Simulation());
    EXPECT_FALSE(vehicles.Speed(car).has_value()) << "nothing has stepped yet";
    scene.Steer(car, { .Throttle = 1.0f });
    scene.Tick(180);
    EXPECT_NEAR(*vehicles.Speed(car), scene.Reader().TryGet<RigidBody>(car)->LinearVelocity.Magnitude(), 0.05f);
    EXPECT_GE(*vehicles.Gear(car), 1);
    EXPECT_GT(*vehicles.EngineSpeed(car), 1000.0f);
    EXPECT_FALSE(vehicles.Gear(scene.Floor).has_value());
    EXPECT_FALSE(vehicles.EngineSpeed(EntityId{}).has_value());
}

TEST_P(AuthoredVehicleOf, FlipsUprightHoweverItLies)
{
    const struct { const char* Name; Vec3d Axis; float Degrees; } lies[] = {
        { "on its back", Vec3d::Forward(), 180.0f },
        { "on its left side", Vec3d::Forward(), -90.0f },
        { "on its right side", Vec3d::Forward(), 90.0f },
        { "on its nose", Vec3d::Right(), -90.0f },
    };
    for (const auto& [name, axis, degrees] : lies)
    {
        SCOPED_TRACE(name);
        Scene scene;
        Transform3f pose = Transform3f::Identity();
        pose.Position = Vec3d(0.0f, degrees == -90.0f && axis.X != 0.0f ? 2.0f : 1.0f, 0.0f);
        pose.Rotation = Quatf::FromAxisAngle(axis, ToRadians(degrees));
        const EntityId vehicle = scene.Drivable(GetParam(), pose);
        scene.Entities().TryGet<RigidBody>(vehicle)->CenterOfMassOffset = Vec3d(0.0f, -0.4f, 0.0f);
        VehicleOperations vehicles(scene.Reader(), scene.Vehicles(), scene.Simulation());
        EXPECT_TRUE(Refused(vehicles.FlipUpright(vehicle).Answer(), VehicleFlipRefusal::NotMade)) << "nothing has stepped yet";
        scene.Tick(2);
        ASSERT_GT(*vehicles.Lean(vehicle), 80.0f);
        ASSERT_TRUE(vehicles.FlipUpright(vehicle).Answer().Accepted());
        scene.Tick(240);
        EXPECT_LT(*vehicles.Lean(vehicle), 3.0f);
        const Vec3d landed = scene.PoseOf(vehicle).Position;
        EXPECT_LT(std::hypot(landed.X, landed.Z), 3.0f) << "it lands where it was";
    }
}

// Upright is along its own up, which a wall gives it.
TEST_P(AuthoredVehicleOf, OnAWallThatIsItsFloorItFlipsUprightOnThat)
{
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
    const Vec3d onTheWall(0.0f, 60.0f, 0.0f);
    for (const float degrees : { 180.0f, 90.0f })
    {
        SCOPED_TRACE(degrees);
        Scene scene;
        const EntityId wall = scene.Solid(Scene::At(onTheWall + turn.RotateVector(Vec3d(0.0f, -0.5f, 0.0f)), turn),
                                          Vec3d(40.0f, 0.5f, 40.0f), std::nullopt);
        scene.Entities().TryGet<Collider>(wall)->Friction = 1.0f;
        const Quatf lies = turn * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(degrees));
        const EntityId vehicle =
            scene.Drivable(GetParam(), Scene::At(onTheWall + turn.RotateVector(Vec3d(0.0f, 1.0f, 0.0f)), lies));
        scene.Entities().TryGet<RigidBody>(vehicle)->CenterOfMassOffset = Vec3d(0.0f, -0.4f, 0.0f);
        scene.Entities().AddComponent<GravityFrame>(vehicle, GravityFrameTurnedBy(turn));
        VehicleOperations vehicles(scene.Reader(), scene.Vehicles(), scene.Simulation());
        scene.Tick(2);
        ASSERT_NEAR(*vehicles.Lean(vehicle), degrees, 10.0f);
        ASSERT_TRUE(vehicles.FlipUpright(vehicle).Answer().Accepted());
        scene.Tick(240);
        EXPECT_LT(*vehicles.Lean(vehicle), 3.0f);
        const Vec3d landed = turn.Conjugate().RotateVector(scene.PoseOf(vehicle).Position - onTheWall);
        EXPECT_LT(std::hypot(landed.X, landed.Z), 3.0f) << "it lands where it was";
        EXPECT_NEAR(landed.Y, Scene::kRide, 0.2f) << "on its wheels";
    }
}
