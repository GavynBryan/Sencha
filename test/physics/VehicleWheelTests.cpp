// A wheel stands on what its chassis would stand on: every rule that lets a body through the
// chassis lets it through the wheels, from the next step on.

#include "VehicleScene.h"

#include <gtest/gtest.h>

#include <algorithm>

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

// The chassis is narrower than its wheels are apart, so a post meets a wheel and not the chassis.
TEST(VehicleWheelShape, DoesNotStandOnTheSideOfWhatItRunsInto)
{
    for (const BodyMotion motion : { BodyMotion::Static, BodyMotion::Dynamic })
    {
        SCOPED_TRACE(static_cast<int>(motion));
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        BodyDesc post = Solid(kOther, motion, CollisionShape::MakeBox(Vec3d(0.2f, 0.5f, 0.2f)),
                              Vec3d(kWheelSide, 0.5f, -8.0f));
        post.Mass = 30.0f;
        (void)world.AddBody(post);
        BodyDesc chassis = Chassis(Vec3d(0.0f, kRideHeight, 0.0f));
        chassis.Shape = CollisionShape::MakeBox(Vec3d(0.5f, kChassisHalf.Y, kChassisHalf.Z));
        const Car car = AddCar(world, chassis);
        Drive(world, car, { .Handbrake = 1.0f }, 60);
        const float settled = world.ReadVehicle(car.Vehicle).Wheels[1].Pose.Position.Y;
        float highest = settled;
        while (Place(world, car).Z > -12.0f && highest < settled + 1.0f)
        {
            Drive(world, car, { .Throttle = 1.0f }, 1);
            highest = std::max(highest, world.ReadVehicle(car.Vehicle).Wheels[1].Pose.Position.Y);
            ASSERT_TRUE(world.IsBodyActive(car.Chassis));
        }
        EXPECT_LT(highest, settled + 0.05f);
    }
}
