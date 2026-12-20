// A wheel stands on what its chassis would stand on: every rule that lets a body through the
// chassis lets it through the wheels, from the next step on.

#include "VehicleScene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
using namespace VehicleScene;

constexpr EntityId kOther{ 3, 1 };
constexpr float kDeckTop = 1.0f;

// Over the plain, so that a wheel let through it finds the plain.
BodyDesc Deck()
{
    BodyDesc desc = Plain(kOther);
    desc.Position.Y += kDeckTop;
    return desc;
}

// What the car stands on three seconds on, and how high its chassis is.
void ExpectStandsOn(PhysicsWorld& world, const Car& car, PhysicsBodyId ground, float top)
{
    Drive(world, car, { .Handbrake = 1.0f }, 180);
    EXPECT_EQ(WheelsOn(world, car, ground), 4);
    EXPECT_NEAR(Place(world, car).Y, kRideHeight + top, 0.02f);
}

// A chassis held clear of the deck by its wheels alone.
struct OnADeck : testing::Test
{
    PhysicsWorld World;
    PhysicsBodyId Floor = World.AddBody(Plain());
    PhysicsBodyId DeckBody;

    Car AddCarOver(const BodyDesc& deck, std::optional<CollisionFilter> collision = {})
    {
        DeckBody = World.AddBody(deck);
        BodyDesc chassis = Chassis(Vec3d(0.0f, kDeckTop + kRideHeight, 0.0f));
        chassis.Collision = collision;
        return AddCar(World, chassis);
    }
};

using VehicleWheels = OnADeck;
} // namespace

TEST_F(VehicleWheels, StandOnWhatTheChassisMeets)
{
    const Car car = AddCarOver(Deck());
    ExpectStandsOn(World, car, DeckBody, kDeckTop);
    EXPECT_EQ(World.ReadVehicle(car.Vehicle).Wheels[0].GroundEntity, kOther);
}

TEST_F(VehicleWheels, PassThroughAChannelTheChassisDoesNotMeet)
{
    constexpr std::uint32_t kGlass = 1u << kFirstGameCollisionChannel;
    BodyDesc deck = Deck();
    deck.Collision = DefaultCollisionFilter(BodyMotion::Static);
    deck.Collision->Is = kGlass;
    CollisionFilter notGlass = DefaultCollisionFilter(BodyMotion::Dynamic);
    notGlass.Meets &= ~kGlass;
    ExpectStandsOn(World, AddCarOver(deck, notGlass), Floor, 0.0f);

    const Car meets = AddCar(World, Vec3d(10.0f, kDeckTop + kRideHeight, 0.0f));
    ExpectStandsOn(World, meets, DeckBody, kDeckTop);
}

TEST_F(VehicleWheels, PassThroughABodyTheChassisIsExcludedFrom)
{
    const Car car = AddCarOver(Deck());
    ExpectStandsOn(World, car, DeckBody, kDeckTop);
    ASSERT_FALSE(World.IsBodyActive(car.Chassis));
    World.ExcludePair(car.Chassis, DeckBody);
    ExpectStandsOn(World, car, Floor, 0.0f);

    const Car other = AddCar(World, Vec3d(10.0f, kDeckTop + kRideHeight, 0.0f));
    ExpectStandsOn(World, other, DeckBody, kDeckTop);
}

TEST_F(VehicleWheels, StandOnTheStaticCollisionTheChassisWasGiven)
{
    BodyDesc set = Deck();
    set.Layer = CollisionLayer::LocalCollision;
    const Car car = AddCarOver(set);
    const PhysicsBodyId lower = World.AddBody([&set] {
        BodyDesc desc = set;
        desc.Position.Y -= 3.0f;
        return desc;
    }());
    ExpectStandsOn(World, car, Floor, 0.0f);

    World.TeleportBody(car.Chassis, Vec3d(0.0f, kDeckTop + kRideHeight, 0.0f), Quatf::Identity());
    World.SetBodyStaticCollision(car.Chassis, { .UsesLocalSet = true, .LocalSet = DeckBody });
    ExpectStandsOn(World, car, DeckBody, kDeckTop);
    World.SetBodyStaticCollision(car.Chassis, { .UsesLocalSet = true, .LocalSet = lower });
    ExpectStandsOn(World, car, lower, kDeckTop - 3.0f);
    World.RemoveBody(lower);
    Drive(World, car, {}, 60);
    EXPECT_EQ(WheelsOn(World, car, PhysicsBodyId{}), 4);
    EXPECT_LT(Place(World, car).Y, -3.0f) << "no static geometry is left to it";
}

TEST_F(VehicleWheels, PassThroughASensor)
{
    BodyDesc sensor = Deck();
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    ExpectStandsOn(World, AddCarOver(sensor), Floor, 0.0f);
}

TEST_F(VehicleWheels, PressOnWhatTheyStandOn)
{
    BodyDesc plank = Solid(kOther, BodyMotion::Dynamic, CollisionShape::MakeBox(Vec3d(2.0f, 0.1f, 1.0f)),
                           Vec3d(0.0f, 0.1f, 2.0f));
    plank.Mass = 40.0f;
    const PhysicsBodyId body = World.AddBody(plank);
    const Car car = AddCar(World, Vec3d(0.0f, kRideHeight + 0.2f, 1.0f - kWheelForward));
    Drive(World, car, { .Throttle = 1.0f }, 30);
    EXPECT_GT(World.GetLinearVelocity(body).Z, 0.5f) << "the driven wheels throw it out behind";
}

// Where a tyre's own grip and the ground's are both all there is.
TEST(VehicleGrip, IsWhatTheTyreAndTheGroundComeTo)
{
    const auto speedOn = [](float friction) {
        PhysicsWorld world;
        BodyDesc ground = Plain();
        ground.Friction = friction;
        (void)world.AddBody(ground);
        const Car car = AddCar(world);
        Drive(world, car, { .Throttle = 1.0f }, 60);
        return world.ReadVehicle(car.Vehicle).ForwardSpeed;
    };
    EXPECT_NEAR(speedOn(0.0f), 0.0f, 0.01f);
    EXPECT_GT(speedOn(1.0f), 1.5f * speedOn(0.1f));
}

TEST(VehicleWheelShape, ClimbsAStepLowerThanItsAxle)
{
    PhysicsWorld world;
    (void)world.AddBody(Plain());
    BodyDesc step = Solid(kOther, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(10.0f, 0.1f, 50.0f)),
                          Vec3d(0.0f, 0.0f, -60.0f));
    step.Friction = 1.0f;
    const PhysicsBodyId kerb = world.AddBody(step);
    const Car car = AddCar(world);
    Drive(world, car, { .Throttle = 1.0f }, 360);
    EXPECT_EQ(WheelsOn(world, car, kerb), 4);
}

namespace
{
// Its wheels stand out 0.4 m past its shape on either side.
BodyDesc NarrowChassis(const Vec3d& position = Vec3d(0.0f, kRideHeight, 0.0f))
{
    BodyDesc chassis = Chassis(position);
    chassis.Shape = CollisionShape::MakeBox(Vec3d(0.5f, kChassisHalf.Y, kChassisHalf.Z));
    return chassis;
}

constexpr float kTyreReach = kWheelSide + 0.1f;
constexpr float kPostFront = -7.8f;

// In the way of the right wheels, and of no other part of a narrow car.
BodyDesc Post(BodyMotion motion)
{
    BodyDesc post = Solid(kOther, motion, CollisionShape::MakeBox(Vec3d(0.2f, 0.5f, 0.2f)),
                          Vec3d(kWheelSide, 0.5f, kPostFront - 0.2f));
    post.Mass = 30.0f;
    return post;
}

// The most any wheel moves in its suspension in one tick of driving at full throttle.
float FurthestAWheelJumps(PhysicsWorld& world, const Car& car, int ticks)
{
    float furthest = 0.0f;
    VehicleReading before = world.ReadVehicle(car.Vehicle);
    for (int tick = 0; tick < ticks; ++tick)
    {
        Drive(world, car, { .Throttle = 1.0f }, 1);
        const VehicleReading after = world.ReadVehicle(car.Vehicle);
        for (std::size_t wheel = 0; wheel < after.WheelCount; ++wheel)
            furthest = std::max(furthest, std::abs(after.Wheels[wheel].Pose.Position.Y
                                                   - before.Wheels[wheel].Pose.Position.Y));
        before = after;
    }
    return furthest;
}

// Where a wheel hangs, or is held, in its suspension.
float HangsAt(const PhysicsWorld& world, const Car& car, std::size_t wheel)
{
    return world.ReadVehicle(car.Vehicle).Wheels[wheel].Pose.Position.Y;
}
} // namespace

TEST(VehicleSolidWheels, AreStoppedByAPostTheChassisMisses)
{
    PhysicsWorld world;
    (void)world.AddBody(Plain());
    (void)world.AddBody(Post(BodyMotion::Static));
    const Car car = AddCar(world, NarrowChassis());
    Drive(world, car, { .Handbrake = 1.0f }, 60);
    float furthest = 0.0f;
    for (int tick = 0; tick < 180; ++tick)
    {
        Drive(world, car, { .Throttle = 1.0f }, 1);
        const Vec3d front = world.GetBodyTransform(car.Chassis)
                                .Position + Pointing(world, car, Vec3d(kWheelSide, 0.0f, 0.0f)
                                                                     + Vec3d::Forward() * (kWheelForward + 0.3f));
        if (std::abs(front.X - kWheelSide) < 0.2f)
            furthest = std::min(furthest, front.Z);
    }
    EXPECT_LT(furthest, kPostFront + 0.5f) << "it came to the post";
    EXPECT_GT(furthest, kPostFront - 0.05f) << "and no further";
}

TEST(VehicleSolidWheels, KnockAwayAPostTheChassisMisses)
{
    PhysicsWorld world;
    (void)world.AddBody(Plain());
    const PhysicsBodyId post = world.AddBody(Post(BodyMotion::Dynamic));
    const Car car = AddCar(world, NarrowChassis());
    Drive(world, car, { .Handbrake = 1.0f }, 60);
    EXPECT_LT(FurthestAWheelJumps(world, car, 180), 0.05f);
    EXPECT_GT((world.GetBodyTransform(post).Position - Vec3d(kWheelSide, 0.5f, kPostFront - 0.2f)).Magnitude(), 1.0f);
}

TEST(VehicleSolidWheels, KeepTheCarOffAWallItSlidesAlong)
{
    PhysicsWorld world;
    (void)world.AddBody(Plain());
    constexpr float kWall = 3.0f;
    (void)world.AddBody(Solid(kOther, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.5f, 2.0f, 100.0f)),
                              Vec3d(kWall + 0.5f, 2.0f, 0.0f)));
    const Car car = AddCar(world, NarrowChassis());
    const Quatf turned = Quatf::FromAxisAngle(Vec3d::Up(), -0.4f);
    world.TeleportBody(car.Chassis, Vec3d(0.0f, kRideHeight, 0.0f), turned);
    Drive(world, car, { .Handbrake = 1.0f }, 60);
    float nearest = 0.0f;
    for (int tick = 0; tick < 240; ++tick)
    {
        Drive(world, car, { .Throttle = 1.0f }, 1);
        for (const float forward : { kWheelForward, -kWheelForward })
            nearest = std::max(nearest, Place(world, car).X
                                            + Pointing(world, car, Vec3d(kTyreReach, 0.0f, 0.0f)
                                                                       + Vec3d::Forward() * forward).X);
    }
    EXPECT_GT(nearest, kWall - 0.1f) << "it came to the wall";
    EXPECT_LT(nearest, kWall + 0.05f);
}

TEST(VehicleSolidWheels, ChangeNothingOfHowTheChassisWeighsAndBalances)
{
    PhysicsWorld world;
    BodyDesc desc = NarrowChassis();
    desc.CenterOfMassOffset = Vec3d(0.0f, -0.4f, 0.1f);
    const PhysicsBodyId plain = world.AddBody(desc);
    desc.Position.X += 10.0f;
    const Car car = AddCar(world, desc);
    const BodyMassProperties bare = world.GetMassProperties(plain);
    const BodyMassProperties wheeled = world.GetMassProperties(car.Chassis);
    EXPECT_EQ(wheeled.Mass, bare.Mass);
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column)
            EXPECT_EQ(wheeled.InverseInertia[row][column], bare.InverseInertia[row][column]);
    EXPECT_NEAR(Place(world, car).Y, desc.Position.Y, 1e-5f);
}

TEST(VehicleSolidWheels, GoWithTheVehicle)
{
    PhysicsWorld world;
    const Car car = AddCar(world, NarrowChassis());
    const auto across = [&] { return world.GetLocalBounds(car.Chassis).Max.X; };
    EXPECT_NEAR(across(), kTyreReach, 0.001f);
    world.RemoveConstraint(car.Vehicle);
    EXPECT_NEAR(across(), 0.5f, 0.001f);
}

// A car nose up against a wall, as one is that has run into it, or rolled toward one beside it.
TEST(VehicleWheelShape, DoesNotStandOnAWallHoweverTheCarLeans)
{
    for (const Vec3d& axis : { Vec3d::Right(), Vec3d::Forward() })
        for (const float degrees : { 0.0f, 8.0f, 12.0f, 20.0f, 32.0f })
            for (const float into : { -0.01f, 0.02f, 0.06f })
            {
                SCOPED_TRACE(testing::Message() << degrees << " degrees, " << into << " m in");
                PhysicsWorld world;
                const Quatf leaning = Quatf::FromAxisAngle(axis, degrees * std::numbers::pi_v<float> / 180.0f);
                BodyDesc desc = NarrowChassis(Vec3d(0.0f, 10.0f, 0.0f));
                desc.Rotation = leaning;
                desc.GravityScale = 0.0f;
                const Car car = AddCar(world, desc);
                const bool ahead = axis == Vec3d::Right();
                // Level with the wheel where it hangs, and up to where that reaches.
                const Vec3d wheel = desc.Position
                    + leaning.RotateVector(Vec3d(kWheelSide, kWheelMountHeight - 0.5f, 0.0f)
                                           + Vec3d::Forward() * kWheelForward);
                const Vec3d half = ahead ? Vec3d(5.0f, 5.0f, 0.5f) : Vec3d(0.5f, 5.0f, 5.0f);
                const Vec3d off = ahead ? Vec3d(0.0f, 0.0f, -(0.3f + 0.5f - into)) : Vec3d(0.1f + 0.5f - into, 0.0f, 0.0f);
                (void)world.AddBody(Solid(kOther, BodyMotion::Static, CollisionShape::MakeBox(half), wheel + off));
                world.Step(kDt);
                EXPECT_NEAR(HangsAt(world, car, 1), kWheelMountHeight - 0.5f, 0.001f);
            }
}

TEST(VehicleWheelShape, StandsOnAWallTheCarDrivesUp)
{
    PhysicsWorld world({ .Gravity = Vec3d::Zero() });
    const PhysicsBodyId wall = world.AddBody(Solid(kOther, BodyMotion::Static,
                                                   CollisionShape::MakeBox(Vec3d(50.0f, 50.0f, 0.5f)),
                                                   Vec3d(0.0f, 0.0f, -0.5f)));
    BodyDesc desc = Chassis(Vec3d(0.0f, 0.0f, kRideHeight));
    desc.Rotation = Quatf::FromAxisAngle(Vec3d::Right(), 0.5f * std::numbers::pi_v<float>);
    const Car car = AddCar(world, desc);
    world.Step(kDt);
    EXPECT_EQ(WheelsOn(world, car, wall), 4);
}
