// What sleeps on a body wakes when the body is set elsewhere (docs/physics/rigid-bodies.md, "Sleep").

#include "VehicleScene.h"

#include <gtest/gtest.h>

#include <string>
#include <tuple>

namespace
{
using namespace VehicleScene;

constexpr EntityId kSupport{ 4, 1 };
constexpr EntityId kOther{ 3, 1 };
constexpr Vec3d kSupportAt(0.0f, 2.0f, 0.0f);

enum class Rests
{
    Crate,
    Car,
};

PhysicsBodyId Put(PhysicsWorld& world, Rests rests)
{
    if (rests == Rests::Crate)
        return world.AddBody(Crate(kSupportAt + Vec3d(0.0f, 1.0f, 0.0f)));
    const Car car = AddCar(world, kSupportAt + Vec3d(0.0f, 0.5f + kRideHeight, 0.0f));
    world.ApplyVehicleControls(car.Vehicle, { .Handbrake = 1.0f });
    return car.Chassis;
}

class MovedSupport : public testing::TestWithParam<std::tuple<Rests, BodyMotion>>
{
protected:
    PhysicsWorld World;
    PhysicsBodyId Support{};
    PhysicsBodyId Sleeper{};

    void SetUp() override
    {
        const auto& [rests, motion] = GetParam();
        (void)World.AddBody(Plain());
        BodyDesc support = Solid(kSupport, motion, CollisionShape::MakeBox(Vec3d(3.0f, 0.5f, 4.0f)), kSupportAt);
        if (motion == BodyMotion::Dynamic)
        {
            support.Position.Y = 0.5f;
            support.Mass = 20000.0f;
        }
        Support = World.AddBody(support);
        Sleeper = Put(World, rests);
        StepTimes(World, 400);
        ASSERT_FALSE(World.IsBodyActive(Sleeper));
    }
    float Height() const { return World.GetBodyTransform(Sleeper).Position.Y; }
};
INSTANTIATE_TEST_SUITE_P(
    Of, MovedSupport,
    testing::Combine(testing::Values(Rests::Crate, Rests::Car),
                     testing::Values(BodyMotion::Static, BodyMotion::Kinematic, BodyMotion::Dynamic)),
    [](const auto& of) {
        const BodyMotion motion = std::get<1>(of.param);
        return std::string(std::get<0>(of.param) == Rests::Crate ? "ACrateOnA" : "ACarOnA")
            + (motion == BodyMotion::Static ? "Static" : motion == BodyMotion::Kinematic ? "Kinematic" : "Dynamic");
    });
} // namespace

TEST_P(MovedSupport, LeavesWhatSleptOnItToFall)
{
    const float before = Height();
    World.TeleportBody(Support, Vec3d(50.0f, 10.0f, 0.0f), Quatf::Identity());
    StepTimes(World, 60);
    EXPECT_LT(Height(), before - 0.5f);
}

TEST_P(MovedSupport, WakesWhatItIsSetInto)
{
    const BodyTransform at = World.GetBodyTransform(Sleeper);
    PhysicsBodyId other = World.AddBody(Solid(kOther, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(3.0f, 0.5f, 4.0f)),
                                              Vec3d(50.0f, 0.5f, 0.0f)));
    StepTimes(World, 200);
    ASSERT_FALSE(World.IsBodyActive(Sleeper));
    World.SetBodyTransform(other, at.Position, at.Rotation);
    EXPECT_TRUE(World.IsBodyActive(Sleeper));
}

TEST(MovedSensor, WakesNothing)
{
    PhysicsWorld world;
    (void)world.AddBody(Plain());
    BodyDesc zone = Solid(kSupport, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(3.0f, 3.0f, 3.0f)), Vec3d::Zero());
    zone.IsTrigger = true;
    zone.Layer = CollisionLayer::Trigger;
    const PhysicsBodyId sensor = world.AddBody(zone);
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    StepTimes(world, 200);
    ASSERT_FALSE(world.IsBodyActive(crate));
    world.SetBodyTransform(sensor, Vec3d(0.5f, 0.0f, 0.0f), Quatf::Identity());
    EXPECT_FALSE(world.IsBodyActive(crate));
}
