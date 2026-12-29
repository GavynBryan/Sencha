// What a wheeled vehicle does with its controls, what it falls with, when it sleeps and what
// becomes of it when a body or the world goes.

#include "BodyTrace.h"
#include "VehicleScene.h"

#include <physics/CharacterMover.h>
#include <physics/VehicleFaults.h>

#include <gtest/gtest.h>

#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace
{
using namespace VehicleScene;

constexpr EntityId kOther{ 3, 1 };
constexpr VehicleControls kParked{ .Handbrake = 1.0f };

class OnAPlain : public testing::Test
{
protected:
    PhysicsWorld World;
    PhysicsBodyId Floor = World.AddBody(Plain());
    Car TheCar = AddCar(World);

    void Drive(const VehicleControls& controls, int ticks) { VehicleScene::Drive(World, TheCar, controls, ticks); }
    VehicleReading Read() const { return World.ReadVehicle(TheCar.Vehicle); }
    float Forward() const { return Place(World, TheCar).Dot(Vec3d::Forward()); }
    void ParkAndSleep()
    {
        Drive(kParked, 240);
        ASSERT_FALSE(World.IsBodyActive(TheCar.Chassis));
    }
};

using WheeledVehicle = OnAPlain;
using VehicleAtRest = OnAPlain;
using VehicleLifetime = OnAPlain;
} // namespace

TEST_F(WheeledVehicle, StandsOnItsWheels)
{
    Drive({}, 120);
    const VehicleReading reading = Read();
    EXPECT_NEAR(Place(World, TheCar).Y, kRideHeight, 0.005f);
    EXPECT_NEAR(Forward(), 0.0f, 0.005f);
    EXPECT_EQ(reading.Gear, 0);
    EXPECT_NEAR(reading.EngineRpm, VehicleEngineDesc{}.MinRpm, 1.0f);
    ASSERT_EQ(reading.WheelCount, 4u);
    const WheeledVehicleDesc desc = CarOn(TheCar.Chassis);
    for (std::size_t index = 0; index < reading.WheelCount; ++index)
    {
        SCOPED_TRACE(index);
        const VehicleWheelReading& wheel = reading.Wheels[index];
        const VehicleWheelMount& mount = desc.Wheels[index].Mount;
        EXPECT_EQ(wheel.Ground, Floor);
        EXPECT_EQ(wheel.GroundEntity, kGround);
        EXPECT_NEAR(wheel.Pose.Position.X, mount.Position.X, 1e-4f);
        EXPECT_NEAR(wheel.Pose.Position.Z, mount.Position.Z, 1e-4f);
        EXPECT_NEAR(wheel.Pose.Position.Y, mount.Radius - kRideHeight, 0.005f) << "on the floor";
        EXPECT_NEAR(AngleBetween(wheel.Pose.Rotation, Quatf::Identity()), 0.0f, 0.02f);
    }
}

TEST_F(WheeledVehicle, AWheelInTheAirStandsOnNothingAndHangsFree)
{
    World.TeleportBody(TheCar.Chassis, Vec3d(0.0f, 5.0f, 0.0f), Quatf::Identity());
    World.Step(kDt);
    const VehicleReading reading = Read();
    for (std::size_t index = 0; index < reading.WheelCount; ++index)
    {
        EXPECT_FALSE(reading.Wheels[index].Ground.IsValid());
        EXPECT_FALSE(reading.Wheels[index].GroundEntity.IsValid());
        EXPECT_NEAR(reading.Wheels[index].Pose.Position.Y, kWheelMountHeight - VehicleSuspension{}.MaxLength, 1e-4f);
    }
}

TEST_F(WheeledVehicle, DrivesForwardThroughItsGears)
{
    Drive({ .Throttle = 1.0f }, 30);
    EXPECT_EQ(Read().Gear, 1);
    EXPECT_GT(Read().EngineRpm, 1500.0f);
    Drive({ .Throttle = 1.0f }, 270);
    const VehicleReading reading = Read();
    EXPECT_GT(Forward(), 40.0f);
    EXPECT_NEAR(Place(World, TheCar).X, 0.0f, 0.1f);
    EXPECT_GE(reading.Gear, 3);
    EXPECT_NEAR(reading.ForwardSpeed, World.GetLinearVelocity(TheCar.Chassis).Dot(Vec3d::Forward()), 0.05f);
    const SavedVehicleState state = World.SaveVehicleState(TheCar.Vehicle);
    EXPECT_NEAR(state.Wheels[0].Spin * VehicleWheelMount{}.Radius, reading.ForwardSpeed, 0.05f)
        << "an undriven wheel rolls";
}

// The top of a wheel that rolls forward goes forward.
TEST_F(WheeledVehicle, AWheelIsDrawnTurningTheWayItRolls)
{
    Drive({ .Throttle = 0.3f }, 30);
    for (int tick = 0; tick < 20; ++tick)
    {
        const Quatf before = Read().Wheels[0].Pose.Rotation;
        Drive({ .Throttle = 0.3f }, 1);
        const Vec3d wasTop = before.Inverse().RotateVector(Vec3d::Up());
        EXPECT_GT(Read().Wheels[0].Pose.Rotation.RotateVector(wasTop).Dot(Vec3d::Forward()), 0.01f);
    }
}

TEST_F(WheeledVehicle, SteersTheWayItIsAsked)
{
    for (const float steering : { -1.0f, 1.0f })
    {
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        const Car car = AddCar(world);
        VehicleScene::Drive(world, car, { .Steering = 0.5f * steering, .Throttle = 0.2f }, 180);
        EXPECT_GT(Place(world, car).X * steering, 1.0f);
        const VehicleReading reading = world.ReadVehicle(car.Vehicle);
        const Vec3d axle = reading.Wheels[0].Pose.Rotation.RotateVector(Vec3d::Right());
        EXPECT_NEAR(std::atan2(axle.Z, axle.X), 0.5f * steering * 0.5f, 1e-3f) << "half of what it may steer";
        EXPECT_NEAR(reading.Wheels[2].Pose.Rotation.RotateVector(Vec3d::Right()).Z, 0.0f, 1e-3f);
    }
}

TEST(WheeledVehicleBrakes, AndHandbrakeEachStopIt)
{
    const auto rollsOn = [](const VehicleControls& controls) {
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        const Car car = AddCar(world);
        Drive(world, car, { .Throttle = 1.0f }, 120);
        const Vec3d from = Place(world, car);
        Drive(world, car, controls, 240);
        return std::pair{ (Place(world, car) - from).Magnitude(), world.ReadVehicle(car.Vehicle).ForwardSpeed };
    };
    const auto [coasted, coasting] = rollsOn({});
    EXPECT_GT(coasting, 2.0f);
    for (const VehicleControls& stop : { VehicleControls{ .Brake = 1.0f }, kParked })
    {
        const auto [slid, speed] = rollsOn(stop);
        EXPECT_NEAR(speed, 0.0f, 0.01f);
        EXPECT_LT(slid, 0.6f * coasted);
    }
}

TEST_F(WheeledVehicle, ThrottleAgainstTheWayItRollsBrakesUntilItStandsStill)
{
    Drive({ .Throttle = 1.0f }, 120);
    int tick = 0;
    for (; Read().ForwardSpeed > 0.2f && tick < 300; ++tick)
    {
        Drive({ .Throttle = -1.0f }, 1);
        ASSERT_GE(Read().Gear, 0) << "no reverse gear while it rolls forward";
    }
    EXPECT_LT(tick, 120);
    Drive({ .Throttle = -1.0f }, 120);
    EXPECT_LT(Read().Gear, 0);
    EXPECT_LT(Read().ForwardSpeed, -3.0f);
    Drive({ .Throttle = 1.0f }, 240);
    EXPECT_GT(Read().Gear, 0);
    EXPECT_GT(Read().ForwardSpeed, 3.0f) << "and the other way round";
}

// It has rolled back by the time the engine pulls, which must not be taken for a wish to stop: braked each
// time, it would change gear for ever.
TEST(WheeledVehicleOnASlope, PullsAwayThoughItHasRolledBack)
{
    const Quatf steep = Quatf::FromAxisAngle(Vec3d(1.0f, 0.0f, 0.0f), -std::numbers::pi_v<float> / 7.2f);
    for (const float throttle : { 0.65f, 0.7f, 0.75f, 0.8f, 1.0f })
    {
        SCOPED_TRACE(throttle);
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        const Car car = AddCar(world);
        Drive(world, car, {}, 60);
        world.SetGravity(steep.RotateVector(Vec3d::Down()) * 9.81f);
        Drive(world, car, {}, 30);
        ASSERT_LT(world.ReadVehicle(car.Vehicle).ForwardSpeed, -0.5f);
        int changes = 0;
        for (int tick = 0; tick < 300; ++tick)
        {
            const int before = world.ReadVehicle(car.Vehicle).Gear;
            Drive(world, car, { .Throttle = throttle }, 1);
            changes += world.ReadVehicle(car.Vehicle).Gear != before ? 1 : 0;
        }
        EXPECT_LE(changes, 2);
        EXPECT_GT(world.ReadVehicle(car.Vehicle).ForwardSpeed, 1.0f);
    }
}

TEST_F(WheeledVehicle, ControlsAreHeldToTheirRange)
{
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    PhysicsWorld world;
    (void)world.AddBody(Plain());
    const Car car = AddCar(world);
    const auto same = [&](const VehicleControls& asked, const VehicleControls& meant) {
        Drive(asked, 30);
        VehicleScene::Drive(world, car, meant, 30);
        EXPECT_EQ(World.SaveVehicleState(TheCar.Vehicle), world.SaveVehicleState(car.Vehicle));
        EXPECT_EQ(Place(World, TheCar), Place(world, car));
    };
    same({ .Steering = 5.0f, .Throttle = 3.0f, .Brake = -1.0f }, { .Steering = 1.0f, .Throttle = 1.0f });
    same({ .Steering = kNaN, .Throttle = kNaN, .Brake = kNaN, .Handbrake = kNaN }, {});
    same({ .Steering = -kInfinity, .Throttle = kInfinity }, { .Steering = -1.0f, .Throttle = 1.0f });
    same({ .Brake = 2.0f, .Handbrake = 9.0f }, { .Brake = 1.0f, .Handbrake = 1.0f });
}

// Speed is over what it stands on, and so is which way it rolls.
TEST(WheeledVehicleOnADeck, StandsStillOnItAndReversesWithoutBraking)
{
    PhysicsWorld world;
    BodyDesc deck = Plain();
    deck.Motion = BodyMotion::Kinematic;
    deck.Layer = CollisionLayer::Moving;
    const PhysicsBodyId floor = world.AddBody(deck);
    const Car car = AddCar(world);
    const Vec3d way = Vec3d::Forward() * 5.0f;
    world.SetLinearVelocity(floor, way);
    world.SetLinearVelocity(car.Chassis, way);
    Drive(world, car, {}, 60);
    EXPECT_NEAR(world.ReadVehicle(car.Vehicle).ForwardSpeed, 0.0f, 0.02f);
    EXPECT_NEAR(world.GetLinearVelocity(car.Chassis).Dot(Vec3d::Forward()), 5.0f, 0.02f);
    Drive(world, car, { .Throttle = -1.0f }, 60);
    EXPECT_LT(world.ReadVehicle(car.Vehicle).ForwardSpeed, -1.0f);
}

namespace
{
// A plain and the car on it, both turned, with what the car falls with pressing it to the plain.
struct Falling
{
    const char* Name;
    Quatf Turn;
    Vec3d Gravity;
    float Scale;
    Vec3d Up = Vec3d::Up();
};

constexpr float kG = 9.81f;
const Quatf kOnItsSide = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), std::numbers::pi_v<float> / 2.0f);
const Quatf kUpsideDown = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), std::numbers::pi_v<float>);

const Falling kFallings[] = {
    { "AWorldOnItsSide", kOnItsSide, kOnItsSide.RotateVector(Vec3d::Down()) * kG, 1.0f },
    { "AWorldUpsideDown", kUpsideDown, Vec3d::Up() * kG, 1.0f },
    { "TwiceTheGravityAtHalfTheScale", Quatf::Identity(), Vec3d::Down() * (2.0f * kG), 0.5f },
    { "AChassisThatFallsUp", kUpsideDown, Vec3d::Down() * kG, -1.0f },
    { "AChassisThatFallsUpInAWorldUpsideDown", Quatf::Identity(), Vec3d::Up() * (4.0f * kG), -0.25f },
    { "AChassisWithAWallForAFloor", kOnItsSide, Vec3d::Down() * kG, 1.0f, kOnItsSide.RotateVector(Vec3d::Up()) },
    { "AChassisThatFallsOffTheOtherWallAtHalfTheScale", kOnItsSide, Vec3d::Down() * (2.0f * kG), -0.5f,
      kOnItsSide.RotateVector(Vec3d::Down()) },
};

using FallingCase = std::tuple<Falling, int>;

// Where the car gets to, as seen from the plain, and how far it leans from upright there.
struct Drove
{
    Vec3d Place;
    float Lean = 0.0f;
    float Speed = 0.0f;
};

Drove DriveOnPlain(const Falling& falling, int collisionSteps)
{
    PhysicsWorld world(PhysicsWorldConfig{ .Gravity = falling.Gravity });
    const BodyTransform turn{ Vec3d::Zero(), falling.Turn };
    const auto turned = [&turn](BodyDesc desc) { return At(desc, Compose(turn, { desc.Position, desc.Rotation })); };
    (void)world.AddBody(turned(Plain()));
    BodyDesc chassis = turned(Chassis(Vec3d(0.0f, kRideHeight, 0.0f)));
    chassis.GravityScale = falling.Scale;
    chassis.Up = falling.Up;
    WheeledVehicleDesc desc = CarOn(world.AddBody(chassis));
    desc.MaxLean = 0.2f;
    const Car car{ desc.Chassis, world.AddWheeledVehicle(desc) };
    for (int tick = 0; tick < 180; ++tick)
    {
        world.ApplyVehicleControls(car.Vehicle, { .Steering = 0.1f, .Throttle = 0.6f });
        world.Step(kDt, collisionSteps);
        EXPECT_EQ(world.GetGravityScale(car.Chassis), falling.Scale);
        EXPECT_EQ(world.GetUp(car.Chassis), falling.Up);
    }
    const Quatf back = falling.Turn.Inverse();
    const Vec3d up = back.RotateVector(Pointing(world, car, Vec3d::Up()));
    return { back.RotateVector(Place(world, car)), std::acos(std::min(up.Y, 1.0f)),
             world.ReadVehicle(car.Vehicle).ForwardSpeed };
}

class VehicleFalls : public testing::TestWithParam<FallingCase>
{
};
INSTANTIATE_TEST_SUITE_P(EveryWay, VehicleFalls, testing::Combine(testing::ValuesIn(kFallings), testing::Values(1, 2)),
                         [](const auto& falling) {
                             return std::string(std::get<0>(falling.param).Name) + "In"
                                 + std::to_string(std::get<1>(falling.param));
                         });
} // namespace

// With what the world's gravity and its own scale come to, and upright is against that.
TEST_P(VehicleFalls, AsItWouldInAWorldThatIsNotTurned)
{
    const auto& [falling, collisionSteps] = GetParam();
    const Drove upright = DriveOnPlain({ "Upright", Quatf::Identity(), Vec3d::Down() * kG, 1.0f }, collisionSteps);
    const Drove drove = DriveOnPlain(falling, collisionSteps);
    ASSERT_GT(upright.Place.Dot(Vec3d::Forward()), 5.0f);
    // Wheels that spin catch again at a moment the last bits of a number decide.
    EXPECT_NEAR(drove.Place.X, upright.Place.X, 0.3f);
    EXPECT_NEAR(drove.Place.Y, upright.Place.Y, 0.01f);
    EXPECT_NEAR(drove.Place.Z, upright.Place.Z, 1.0f);
    EXPECT_NEAR(drove.Lean, upright.Lean, 0.01f);
    EXPECT_NEAR(drove.Speed, upright.Speed, 1.5f);
}

TEST(WheeledVehicleGravity, StandsLowerWhereItFallsHarder)
{
    const auto heightAt = [](float gravity) {
        PhysicsWorld world(PhysicsWorldConfig{ .Gravity = Vec3d::Down() * gravity });
        (void)world.AddBody(Plain());
        const Car car = AddCar(world);
        Drive(world, car, {}, 180);
        return Place(world, car).Y;
    };
    EXPECT_GT(heightAt(0.5f * kG) - heightAt(kG), 0.03f);
}

TEST(WheeledVehicleLean, IsHeldToItsLimit)
{
    const auto leanAfterAPush = [](float maxLean) {
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        WheeledVehicleDesc desc = CarOn(world.AddBody(Chassis(Vec3d(0.0f, kRideHeight, 0.0f))));
        desc.MaxLean = maxLean;
        const Car car{ desc.Chassis, world.AddWheeledVehicle(desc) };
        world.ApplyAngularImpulse(car.Chassis, Vec3d::Forward() * 7000.0f);
        float most = 0.0f;
        for (int tick = 0; tick < 120; ++tick)
        {
            world.Step(kDt);
            most = std::max(most, std::acos(std::min(Pointing(world, car, Vec3d::Up()).Y, 1.0f)));
        }
        return most;
    };
    EXPECT_GT(leanAfterAPush(std::numbers::pi_v<float>), 1.0f);
    EXPECT_LT(leanAfterAPush(0.3f), 0.35f);
}

// The backend would go on holding it to what was upright before, which no two worlds need agree on.
TEST(WheeledVehicleLean, IsFreeWhereNothingFalls)
{
    for (const auto& [gravity, scale] : { std::pair{ 0.0f, 1.0f }, std::pair{ kG, 0.0f } })
    {
        PhysicsWorld world(PhysicsWorldConfig{ .Gravity = Vec3d::Down() * gravity });
        BodyDesc chassis = Chassis(Vec3d(0.0f, 50.0f, 0.0f));
        chassis.GravityScale = scale;
        WheeledVehicleDesc desc = CarOn(world.AddBody(chassis));
        desc.MaxLean = 0.3f;
        const Car car{ desc.Chassis, world.AddWheeledVehicle(desc) };
        world.SetAngularVelocity(car.Chassis, Vec3d::Forward());
        StepTimes(world, 120);
        EXPECT_LT(Pointing(world, car, Vec3d::Up()).Y, 0.0f) << "it has turned past its side";
        world.SetGravity(Vec3d::Down() * kG);
        world.SetBodyGravity(car.Chassis, 1.0f, Vec3d::Up());
        StepTimes(world, 60);
        EXPECT_GT(Pointing(world, car, Vec3d::Up()).Y, std::cos(0.35f)) << "and is held again once it falls";
    }
}

TEST_F(VehicleAtRest, SleepsParkedAndWakesForOtherControls)
{
    ParkAndSleep();
    const Vec3d parked = Place(World, TheCar);
    Drive(kParked, 60);
    EXPECT_FALSE(World.IsBodyActive(TheCar.Chassis)) << "the same controls again";
    EXPECT_EQ(Place(World, TheCar), parked);
    Drive({ .Throttle = 1.0f }, 60);
    EXPECT_TRUE(World.IsBodyActive(TheCar.Chassis));
    EXPECT_GT(Forward() - parked.Dot(Vec3d::Forward()), 1.0f);
}

TEST_F(VehicleAtRest, FallsWhenWhatItStandsOnGoes)
{
    ParkAndSleep();
    World.RemoveBody(Floor);
    Drive(kParked, 60);
    EXPECT_LT(Place(World, TheCar).Y, -3.0f);
}

// At once, and not when it reaches the belly.
TEST_F(VehicleAtRest, RidesWhatRisesUnderItsWheels)
{
    World.RemoveBody(Floor);
    BodyDesc lift = Plain();
    lift.Motion = BodyMotion::Kinematic;
    lift.Layer = CollisionLayer::Moving;
    Floor = World.AddBody(lift);
    ParkAndSleep();
    World.SetLinearVelocity(Floor, Vec3d::Up());
    Drive(kParked, 15);
    EXPECT_NEAR(Place(World, TheCar).Y, kRideHeight + 0.25f, 0.1f);
}

// A plate too low to meet the chassis or its solid wheels, and nothing the wheels stood on as it fell asleep.
TEST_F(VehicleAtRest, RisesOnToWhatSlidesUnderItsWheels)
{
    ParkAndSleep();
    constexpr float kTop = 0.06f;
    BodyDesc plate = Solid(kOther, BodyMotion::Kinematic, CollisionShape::MakeBox(Vec3d(2.0f, kTop, 4.0f)),
                           Vec3d(6.0f, 0.0f, 0.0f));
    const PhysicsBodyId body = World.AddBody(plate);
    World.SetLinearVelocity(body, Vec3d(-6.0f, 0.0f, 0.0f));
    Drive(kParked, 60);
    World.SetLinearVelocity(body, Vec3d::Zero());
    Drive(kParked, 60);
    EXPECT_EQ(WheelsOn(World, TheCar, body), 4);
    EXPECT_NEAR(Place(World, TheCar).Y, kRideHeight + kTop, 0.02f);
}

TEST_F(VehicleAtRest, WakesForAGravityThatChanges)
{
    ParkAndSleep();
    World.SetGravity(Vec3d::Up() * kG);
    Drive(kParked, 60);
    EXPECT_GT(Place(World, TheCar).Y, 3.0f);
}

TEST_F(VehicleLifetime, GoesWithItsChassis)
{
    Drive({ .Throttle = 1.0f }, 30);
    ASSERT_EQ(World.ConstraintCount(), 1u);
    World.RemoveBody(TheCar.Chassis);
    EXPECT_EQ(World.ConstraintCount(), 0u);
    EXPECT_FALSE(World.IsConstraintValid(TheCar.Vehicle));
    Drive({ .Throttle = 1.0f }, 30);
    EXPECT_EQ(Read().WheelCount, 0u);
    EXPECT_EQ(World.SaveVehicleState(TheCar.Vehicle), SavedVehicleState{});
    EXPECT_FALSE(World.RestoreVehicleState(TheCar.Vehicle, { .EngineRpm = 1000.0f }));

    // What takes the freed places is another vehicle, which the old name does not reach.
    const Car next = AddCar(World);
    EXPECT_EQ(next.Vehicle.Index, TheCar.Vehicle.Index);
    EXPECT_EQ(Read().WheelCount, 0u);
    EXPECT_EQ(World.ReadVehicle(next.Vehicle).WheelCount, 4u);
}

TEST_F(VehicleLifetime, TakenOffAChassisLeavesItOnItsBelly)
{
    ParkAndSleep();
    EXPECT_FALSE(World.CanCarryVehicle(TheCar.Chassis));
    World.RemoveConstraint(TheCar.Vehicle);
    EXPECT_TRUE(World.CanCarryVehicle(TheCar.Chassis));
    StepTimes(World, 120);
    EXPECT_NEAR(Place(World, TheCar).Y, kChassisHalf.Y, 0.03f);
    TheCar.Vehicle = World.AddWheeledVehicle(CarOn(TheCar.Chassis));
    EXPECT_TRUE(TheCar.Vehicle.IsValid()) << "and another may be put on";
}

TEST_F(VehicleLifetime, MovesWithItsWorld)
{
    PhysicsWorld moved = std::move(World);
    VehicleScene::Drive(moved, TheCar, { .Throttle = 1.0f }, 60);
    EXPECT_GT(Place(moved, TheCar).Dot(Vec3d::Forward()), 1.0f);
}

TEST(VehicleAndMover, MayGoInEitherOrder)
{
    for (const bool moverFirst : { true, false })
    {
        std::optional<PhysicsWorld> world(std::in_place);
        (void)world->AddBody(Plain());
        const Car car = AddCar(*world);
        std::optional<CharacterMover> mover(std::in_place, *world, CharacterMoverConfig{}, Vec3d(3.0f, 0.95f, 0.0f));
        world->ExcludePair(mover->Body(), car.Chassis);
        Drive(*world, car, { .Throttle = 1.0f }, 30);
        if (moverFirst)
            mover.reset();
        world->RemoveBody(car.Chassis);
        world->Step(kDt);
        mover.reset();
        world->Step(kDt);
        EXPECT_EQ(world->ConstraintCount(), 0u);
        (void)AddCar(*world);
        world.reset(); // with a vehicle still in it
    }
}

// Two that push the same raft about, which is where it shows which of them is solved first.
TEST(VehicleOrder, IsAsListedWhateverElseIsListedWithIt)
{
    const auto run = [](bool swapped, bool listed) {
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        const PhysicsBodyId raft = world.AddBody(Solid(
            kOther, BodyMotion::Dynamic, CollisionShape::MakeBox(Vec3d(2.0f, 0.1f, 6.0f)), Vec3d(0.0f, 0.1f, 0.0f)));
        Car cars[2] = { { .Chassis = world.AddBody(Chassis(Vec3d(0.0f, kRideHeight + 0.2f, -3.0f))) },
                        { .Chassis = world.AddBody(Chassis(Vec3d(0.0f, kRideHeight + 0.2f, 3.0f))) } };
        for (const int made : { swapped ? 1 : 0, swapped ? 0 : 1 })
            cars[made].Vehicle = world.AddWheeledVehicle(CarOn(cars[made].Chassis));
        const PhysicsConstraintId bar = world.AddBallConstraint({ .A = cars[0].Chassis,
                                                                  .B = cars[1].Chassis,
                                                                  .AnchorInA = Vec3d(0.0f, 0.0f, 3.0f),
                                                                  .AnchorInB = Vec3d(0.0f, 0.0f, -3.0f) });
        if (listed)
            world.OrderConstraints(std::vector{ bar, cars[0].Vehicle, cars[1].Vehicle });
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 180; ++tick)
        {
            world.ApplyVehicleControls(cars[0].Vehicle, { .Steering = 0.2f, .Throttle = 1.0f });
            world.Step(kDt);
            HashBodies(hash, world, std::vector{ raft, cars[0].Chassis, cars[1].Chassis });
        }
        return hash;
    };
    const std::uint64_t inOrder = run(false, false);
    EXPECT_NE(run(true, false), inOrder) << "the order has to be one that shows";
    EXPECT_EQ(run(true, true), inOrder);
}

// Held by a point of it to the world, it pulls with all its wheels: whatever is solved last is what comes true.
TEST(VehicleOrder, IsBeforeEveryJointWhicheverWasMadeFirst)
{
    for (const bool jointFirst : { true, false })
    {
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        Car car{ .Chassis = world.AddBody(Chassis(Vec3d(0.0f, kRideHeight, 0.0f))) };
        const Vec3d hook(0.5f, 0.2f, 2.0f);
        const auto tie = [&] {
            (void)world.AddBallConstraint({ .A = car.Chassis,
                                            .B = JointEnd::World(),
                                            .AnchorInA = hook,
                                            .AnchorInB = hook + Vec3d(0.0f, kRideHeight, 0.0f) });
        };
        if (jointFirst)
            tie();
        car.Vehicle = world.AddWheeledVehicle(CarOn(car.Chassis));
        if (!jointFirst)
            tie();
        float fastest = 0.0f;
        for (int tick = 0; tick < 120; ++tick)
        {
            const Vec3d arm = world.GetBodyTransform(car.Chassis).Rotation.RotateVector(hook);
            Drive(world, car, { .Steering = 0.3f, .Throttle = 1.0f }, 1);
            fastest = std::max(fastest, (world.GetLinearVelocity(car.Chassis)
                                         + world.GetAngularVelocity(car.Chassis).Cross(arm)).Magnitude());
        }
        EXPECT_LT(fastest, 1e-5f);
    }
}

// A joint holds it where it is and the pose takes it a little away, with more strength than that needs.
TEST(DrivenPoseOrder, IsAfterEveryJointWhicheverWasMadeFirst)
{
    for (const bool jointFirst : { true, false })
    {
        PhysicsWorld world;
        const Vec3d at(0.0f, 5.0f, 0.0f);
        const PhysicsBodyId crate = world.AddBody(Crate(at, kOther));
        const auto tie = [&] {
            (void)world.AddBallConstraint({ .A = crate, .B = JointEnd::World(), .AnchorInB = at });
        };
        if (jointFirst)
            tie();
        DrivenPoseConstraintDesc carried;
        carried.Follower = crate;
        const PhysicsConstraintId pose = world.AddDrivenPoseConstraint(carried);
        if (!jointFirst)
            tie();
        world.SetDrivenPoseTarget(pose, { .WorldFrame = { at + Vec3d(0.002f, 0.0f, 0.0f), Quatf::Identity() } });
        world.Step(kDt);
        EXPECT_GT(world.GetLinearVelocity(crate).X, 0.1f);
    }
}

TEST(VehicleDescription, SaysWhatIsWrongWithIt)
{
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    using Spoil = std::function<void(WheeledVehicleDesc&)>;
    const std::pair<VehicleFault, Spoil> spoils[] = {
        { VehicleFault::None, [](auto&) {} },
        { VehicleFault::None, [](auto& desc) { desc.MaxSlipRatio = kInfinity; } },
        { VehicleFault::WheelCount, [](auto& desc) { desc.Wheels.clear(); } },
        { VehicleFault::WheelCount, [](auto& desc) { desc.Wheels.resize(kMaxVehicleWheels + 1); } },
        { VehicleFault::WheelMount, [](auto& desc) { desc.Wheels[1].Mount.Radius = 0.0f; } },
        { VehicleFault::WheelMount, [](auto& desc) { desc.Wheels[3].Mount.Position.X = kNaN; } },
        { VehicleFault::Suspension, [](auto& desc) { desc.Wheels[0].Mount.Suspension.MinLength = 0.5f; } },
        { VehicleFault::Suspension, [](auto& desc) { desc.Wheels[0].Mount.Suspension.FrequencyHz = 0.0f; } },
        { VehicleFault::Wheel, [](auto& desc) { desc.Wheels[0].Inertia = 0.0f; } },
        { VehicleFault::Wheel, [](auto& desc) { desc.Wheels[0].MaxSteer = 1.6f; } },
        { VehicleFault::Wheel, [](auto& desc) { desc.Wheels[0].MaxBrakeTorque = -1.0f; } },
        { VehicleFault::Grip, [](auto& desc) { desc.Wheels[2].Along.SlidingSlip = 0.01f; } },
        { VehicleFault::Grip, [](auto& desc) { desc.Wheels[2].Across.Peak = kNaN; } },
        { VehicleFault::Engine, [](auto& desc) { desc.Engine.MinRpm = desc.Engine.MaxRpm; } },
        { VehicleFault::Engine, [](auto& desc) { desc.Engine.MaxTorque = kInfinity; } },
        { VehicleFault::Gears, [](auto& desc) { desc.Gears.Forward.clear(); } },
        { VehicleFault::Gears, [](auto& desc) { desc.Gears.Reverse = { -2.9f }; } },
        { VehicleFault::ShiftSpeeds, [](auto& desc) { desc.Gears.ShiftDownRpm = desc.Gears.ShiftUpRpm; } },
        { VehicleFault::ShiftSpeeds, [](auto& desc) { desc.Gears.ShiftUpRpm = desc.Engine.MaxRpm; } },
        { VehicleFault::Differentials, [](auto& desc) { desc.Differentials.clear(); } },
        { VehicleFault::Differentials, [](auto& desc) { desc.Differentials[0].RightWheel = 4; } },
        { VehicleFault::Differentials, [](auto& desc) { desc.Differentials.push_back(desc.Differentials[0]); } },
        { VehicleFault::Differentials, [](auto& desc) { desc.Differentials[0] = {}; } },
        { VehicleFault::Differentials, [](auto& desc) { desc.Differentials[0].TorqueShare = 0.0f; } },
        { VehicleFault::Differentials, [](auto& desc) { desc.MaxSlipRatio = 1.0f; } },
        { VehicleFault::Lean, [](auto& desc) { desc.MaxLean = 0.0f; } },
        { VehicleFault::Lean, [](auto& desc) { desc.MaxLean = kNaN; } },
    };
    PhysicsWorld world;
    const PhysicsBodyId chassis = world.AddBody(Chassis(Vec3d::Zero()));
    for (const auto& [fault, spoil] : spoils)
    {
        SCOPED_TRACE(DescribeVehicleFault(fault));
        SCOPED_TRACE(&spoil - &spoils[0].second);
        WheeledVehicleDesc desc = CarOn(chassis);
        spoil(desc);
        EXPECT_EQ(FaultOf(desc), fault);
        EXPECT_FALSE(DescribeVehicleFault(fault).empty());
    }
}

TEST(VehicleDescription, IsRefusedWithAFaultOrNoChassisToCarryIt)
{
    PhysicsWorld world;
    const auto refused = [&world](const WheeledVehicleDesc& desc) {
        const uint32_t before = world.ConstraintCount();
#ifdef NDEBUG
        EXPECT_FALSE(world.AddWheeledVehicle(desc).IsValid());
#else
        EXPECT_DEATH((void)world.AddWheeledVehicle(desc), "A vehicle needs");
#endif
        EXPECT_EQ(world.ConstraintCount(), before);
    };
    WheeledVehicleDesc noWheels = CarOn(world.AddBody(Chassis(Vec3d::Zero())));
    noWheels.Wheels.clear();
    refused(noWheels);

    const PhysicsBodyId floor = world.AddBody(Plain());
    EXPECT_FALSE(world.CanCarryVehicle(floor));
    refused(CarOn(floor));
    refused(CarOn(PhysicsBodyId{}));
    refused(CarOn(AddCar(world).Chassis));
}

namespace
{
// Two cars in turn speeding, turning, braking, reversing and handbraking over a floor with a step
// and a crate in the way, one towing a third chassis.
std::uint64_t RunVehicleScene()
{
    PhysicsWorld world;
    std::vector<PhysicsBodyId> bodies{ world.AddBody(Plain()) };
    (void)world.AddBody(Solid(kOther, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(3.0f, 0.1f, 1.0f)),
                              Vec3d(0.0f, 0.0f, -12.0f)));
    const Car cars[] = { AddCar(world, Vec3d(0.0f, 2.0f, 0.0f)), AddCar(world, Vec3d(6.0f, kRideHeight, 0.0f)) };
    BodyDesc crate = Crate(Vec3d(6.2f, 0.5f, -15.0f), kOther);
    crate.Mass = 50.0f;
    for (const PhysicsBodyId body : { cars[0].Chassis, cars[1].Chassis, world.AddBody(crate) })
        bodies.push_back(body);
    const Car towed = AddCar(world, Vec3d(0.0f, 2.0f, 5.0f));
    bodies.push_back(towed.Chassis);
    (void)world.AddBallConstraint({ .A = cars[0].Chassis,
                                    .B = towed.Chassis,
                                    .AnchorInA = Vec3d(0.0f, 0.0f, 2.5f),
                                    .AnchorInB = Vec3d(0.0f, 0.0f, -2.5f) });

    std::uint64_t hash = kFnv1aOffsetBasis;
    for (int tick = 0; tick < 600; ++tick)
    {
        for (int car = 0; car < 2; ++car)
            world.ApplyVehicleControls(cars[car].Vehicle, Course(tick + 90 * car));
        world.Step(kDt);
        HashBodies(hash, world, bodies);
        for (const Car& car : cars)
            for (const SavedVehicleWheel& wheel : world.SaveVehicleState(car.Vehicle).Wheels)
                HashFnv1aValue(hash, wheel.Spin);
    }
    return hash;
}
} // namespace

// One constant for every platform and build configuration, as PhysicsWorld.TraceHashIsStable.
TEST(VehicleTrace, HashIsStable)
{
    constexpr std::uint64_t kExpected = 0x0fec5f2a7a1d4a2full;
    const std::uint64_t first = RunVehicleScene();
    EXPECT_EQ(first, RunVehicleScene()) << "the same scene twice in one process";
    EXPECT_EQ(first, kExpected) << std::hex << "0x" << first;
}
