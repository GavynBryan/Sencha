// What differs where tracks and not wheels are driven: how it steers, and that a track turns all its
// wheels. What it shares with a car is in VehicleTests.cpp, and its state in VehicleStateTests.cpp.

#include "BodyTrace.h"
#include "VehicleScene.h"

#include <physics/VehicleFaults.h>

#include <gtest/gtest.h>

#include <functional>
#include <limits>
#include <utility>

namespace
{
using namespace VehicleScene;

class TrackedVehicle : public testing::Test
{
protected:
    PhysicsWorld World;
    PhysicsBodyId Floor = World.AddBody(Plain());
    Car Tank = AddTank(World);

    void Drive(const VehicleControls& controls, int ticks) { VehicleScene::Drive(World, Tank, controls, ticks); }
    VehicleReading Read() const { return World.ReadVehicle(Tank.Vehicle); }
    // About up, so a turn to the left is above zero.
    float TurnSpeed() const { return World.GetAngularVelocity(Tank.Chassis).Y; }
};
} // namespace

TEST_F(TrackedVehicle, StandsOnEveryWheelAndSleeps)
{
    Drive({ .Handbrake = 1.0f }, 240);
    EXPECT_EQ(Read().WheelCount, 8u);
    EXPECT_EQ(WheelsOn(World, Tank, Floor), 8);
    EXPECT_FALSE(World.IsBodyActive(Tank.Chassis));
    const VehicleReading reading = Read();
    for (std::size_t wheel = 0; wheel < 8; ++wheel)
        EXPECT_EQ(reading.Wheels[wheel].Pose.Position.X < 0.0f, wheel < 4) << "the left track's come first";
}

TEST_F(TrackedVehicle, DrivesStraightAndItsWheelsRollWithIt)
{
    Drive({ .Throttle = 1.0f }, 240);
    EXPECT_GT(Place(World, Tank).Dot(Vec3d::Forward()), 10.0f);
    EXPECT_NEAR(Place(World, Tank).X, 0.0f, 0.05f);
    EXPECT_GT(Read().Gear, 1);
    const SavedVehicleState state = World.SaveVehicleState(Tank.Vehicle);
    EXPECT_FLOAT_EQ(state.TrackSpins[0], state.TrackSpins[1]);
    for (std::size_t wheel = 0; wheel < 8; ++wheel)
        EXPECT_FLOAT_EQ(state.Wheels[wheel].Spin, state.TrackSpins[0]);
}

TEST_F(TrackedVehicle, SteersByTheSpeedOfItsTracks)
{
    for (const float steering : { -1.0f, 1.0f })
    {
        Drive({ .Steering = steering, .Throttle = 0.5f }, 120);
        EXPECT_LT(TurnSpeed() * steering, -0.1f);
        EXPECT_GT(Read().ForwardSpeed, 0.5f);
        const SavedVehicleState state = World.SaveVehicleState(Tank.Vehicle);
        const float left = state.TrackSpins[0];
        const float right = state.TrackSpins[1];
        const float share = TrackedVehicleDesc{}.InnerTrackSpeed;
        EXPECT_NEAR(steering < 0.0f ? left / right : right / left, share, 1e-3f);
    }
}

TEST_F(TrackedVehicle, TurnsOnTheSpotWhereItStands)
{
    for (const float steering : { -1.0f, 1.0f })
    {
        Drive({ .Brake = 1.0f }, 120);
        const Vec3d from = Place(World, Tank);
        for (int tick = 0; tick < 600; ++tick)
        {
            Drive({ .Steering = 0.5f * steering }, 1);
            EXPECT_LT(-TurnSpeed() * steering, TrackedVehicleDesc{}.PivotSpeed * 0.55f);
        }
        EXPECT_GT(-TurnSpeed() * steering, TrackedVehicleDesc{}.PivotSpeed * 0.35f);
        EXPECT_LT((Place(World, Tank) - from).Magnitude(), 0.2f);
    }
    Drive({ .Steering = 1.0f, .Handbrake = 1.0f }, 120);
    EXPECT_NEAR(TurnSpeed(), 0.0f, 0.01f) << "and not while it is braked";
}

TEST_F(TrackedVehicle, BrakesTurnsRoundAndHoldsOnItsHandbrake)
{
    Drive({ .Throttle = 1.0f }, 180);
    Drive({ .Throttle = -1.0f }, 1);
    EXPECT_GT(Read().Gear, 0) << "braked first";
    Drive({ .Throttle = -1.0f }, 240);
    EXPECT_LT(Read().ForwardSpeed, -1.0f);
    Drive({ .Handbrake = 1.0f }, 240);
    EXPECT_NEAR(Read().ForwardSpeed, 0.0f, 0.01f);
}

TEST(TrackedVehicleDescription, SaysWhatIsWrongWithIt)
{
    using Spoil = std::function<void(TrackedVehicleDesc&)>;
    const std::pair<VehicleFault, Spoil> spoils[] = {
        { VehicleFault::None, [](auto&) {} },
        { VehicleFault::WheelCount, [](auto& desc) { desc.Left.Wheels.resize(5); } },
        { VehicleFault::WheelCount, [](auto& desc) { desc.Left.Wheels.clear(), desc.Right.Wheels.clear(); } },
        { VehicleFault::Track, [](auto& desc) { desc.Right.Wheels.clear(); } },
        { VehicleFault::Track, [](auto& desc) { desc.Left.DrivenWheel = 4; } },
        { VehicleFault::Track, [](auto& desc) { desc.Left.Ratio = 0.0f; } },
        { VehicleFault::Track, [](auto& desc) { desc.Right.GripAcross = -1.0f; } },
        { VehicleFault::Track, [](auto& desc) { desc.InnerTrackSpeed = 0.0f; } },
        { VehicleFault::Track, [](auto& desc) { desc.PivotSpeed = 0.0f; } },
        { VehicleFault::WheelMount, [](auto& desc) { desc.Right.Wheels[3].Width = 0.0f; } },
        { VehicleFault::Suspension, [](auto& desc) { desc.Left.Wheels[0].Suspension.DampingRatio = -1.0f; } },
        { VehicleFault::Engine, [](auto& desc) { desc.Engine.Inertia = 0.0f; } },
        { VehicleFault::Gears, [](auto& desc) { desc.Gears.Reverse.clear(); } },
        { VehicleFault::ShiftSpeeds, [](auto& desc) { desc.Gears.ShiftUpRpm = 4000.0f; } },
        { VehicleFault::Lean, [](auto& desc) { desc.MaxLean = 4.0f; } },
    };
    PhysicsWorld world;
    const PhysicsBodyId chassis = world.AddBody(Chassis(Vec3d::Zero()));
    for (const auto& [fault, spoil] : spoils)
    {
        SCOPED_TRACE(&spoil - &spoils[0].second);
        TrackedVehicleDesc desc = TankOn(chassis);
        spoil(desc);
        EXPECT_EQ(FaultOf(desc), fault) << DescribeVehicleFault(fault);
    }
    TrackedVehicleDesc spoilt = TankOn(chassis);
    spoilt.InnerTrackSpeed = std::numeric_limits<float>::quiet_NaN();
#ifdef NDEBUG
    EXPECT_FALSE(world.AddTrackedVehicle(spoilt).IsValid());
#else
    EXPECT_DEATH((void)world.AddTrackedVehicle(spoilt), "A vehicle needs");
#endif
}

// A scene of its own beside VehicleTrace's, whose hash says that cars go as they did before there were tanks.
TEST(TrackedVehicleTrace, HashIsStable)
{
    const auto run = [] {
        PhysicsWorld world;
        (void)world.AddBody(Plain());
        (void)world.AddBody(Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(3.0f, 0.1f, 1.0f)),
                                  Vec3d(0.0f, 0.0f, -8.0f)));
        const Car tank = AddTank(world, Vec3d(0.0f, 2.0f, 0.0f));
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 600; ++tick)
        {
            const VehicleControls last{ .Steering = -1.0f, .Brake = tick < 480 ? 1.0f : 0.0f };
            world.ApplyVehicleControls(tank.Vehicle, tick < 400 ? Course(tick) : last);
            world.Step(kDt);
            HashBodies(hash, world, std::vector{ tank.Chassis });
            for (const float spin : world.SaveVehicleState(tank.Vehicle).TrackSpins)
                HashFnv1aValue(hash, spin);
        }
        EXPECT_GT(world.GetAngularVelocity(tank.Chassis).Y, 0.5f) << "on the spot at the end";
        return hash;
    };
    constexpr std::uint64_t kExpected = 0x3b498cfab877504cull;
    const std::uint64_t first = run();
    EXPECT_EQ(first, run()) << "the same scene twice in one process";
    EXPECT_EQ(first, kExpected) << std::hex << "0x" << first;
}
