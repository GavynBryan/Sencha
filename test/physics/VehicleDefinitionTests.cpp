// What data says a vehicle is made of (docs/physics/vehicles.md, "Authoring one").

#include "AuthoredVehicleScene.h"

#include <math/Angle.h>
#include <physics/VehicleFaults.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace
{
WheeledVehicleDesc Wheeled(std::string_view data)
{
    return std::get<WheeledVehicleDesc>(AuthoredVehicleScene::Compiled(data)->Description);
}

TrackedVehicleDesc Tracked(std::string_view data)
{
    return std::get<TrackedVehicleDesc>(AuthoredVehicleScene::Compiled(data)->Description);
}

std::string ErrorOf(std::string_view data)
{
    return CompileVehicleDefinition(*JsonParse(data)).Error;
}
} // namespace

TEST(VehicleDefinition, NumbersWheelsAxleByAxleLeftBeforeRight)
{
    const WheeledVehicleDesc car = Wheeled(kCarData);
    ASSERT_EQ(car.Wheels.size(), 4u);
    const Vec3d forward = Vec3d::Forward() * 1.4f;
    const Vec3d side(0.8f, 0.0f, 0.0f);
    const Vec3d up(0.0f, -0.2f, 0.0f);
    const Vec3d places[] = { forward - side + up, forward + side + up, side * -1.0f - forward + up, side - forward + up };
    for (std::size_t wheel = 0; wheel < 4; ++wheel)
        EXPECT_LT((car.Wheels[wheel].Mount.Position - places[wheel]).Magnitude(), 1e-6f) << wheel;
    ASSERT_EQ(car.Differentials.size(), 1u);
    EXPECT_EQ(car.Differentials[0].LeftWheel, 2u);
    EXPECT_EQ(car.Differentials[0].RightWheel, 3u);
}

TEST(VehicleDefinition, WhatIsLeftOutIsAsADescriptionHasIt)
{
    const WheeledVehicleDesc car = Wheeled(R"({ "wheeled": { "axles": [
        { "forward": 0, "height": 0, "spacing": 1, "drive": {} } ] } })");
    const VehicleWheelDesc wheel;
    EXPECT_EQ(car.Wheels[0].Mount.Radius, wheel.Mount.Radius);
    EXPECT_EQ(car.Wheels[0].Mount.Suspension.FrequencyHz, wheel.Mount.Suspension.FrequencyHz);
    EXPECT_EQ(car.Wheels[0].MaxSteer, wheel.MaxSteer);
    EXPECT_EQ(car.Wheels[0].Across.PeakSlip, wheel.Across.PeakSlip);
    EXPECT_EQ(car.Engine.MaxTorque, VehicleEngineDesc{}.MaxTorque);
    EXPECT_EQ(car.Gears.Forward, VehicleGearsDesc{}.Forward);
    EXPECT_EQ(car.MaxLean, WheeledVehicleDesc{}.MaxLean);
}

TEST(VehicleDefinition, ReadsEveryPartOfACarInWhatADesignerWritesItIn)
{
    const WheeledVehicleDesc car = Wheeled(R"({ "wheeled": { "max_lean": 60, "max_slip_ratio": 2,
        "engine": { "max_torque": 300 }, "gears": { "forward": [4, 2], "reverse": [3], "shift_seconds": 0.25 },
        "axles": [ { "forward": 1, "height": -0.1, "spacing": 1.5, "radius": 0.4, "steer": 30, "brake": 900,
            "suspension": { "frequency": 2 }, "grip_along": { "peak": 1.5 },
            "grip_across": { "peak_slip": 5, "sliding_slip": 25 },
            "drive": { "ratio": 5, "right_share": 0.4 } } ] } })");
    EXPECT_FLOAT_EQ(car.MaxLean, ToRadians(60.0f));
    EXPECT_EQ(car.MaxSlipRatio, 2.0f);
    EXPECT_EQ(car.Engine.MaxTorque, 300.0f);
    EXPECT_EQ(car.Gears.Forward, (std::vector<float>{ 4.0f, 2.0f }));
    EXPECT_EQ(car.Gears.Reverse, (std::vector<float>{ 3.0f }));
    EXPECT_EQ(car.Gears.ShiftSeconds, 0.25f);
    for (const VehicleWheelDesc& wheel : car.Wheels)
    {
        EXPECT_EQ(wheel.Mount.Radius, 0.4f);
        EXPECT_EQ(wheel.Mount.Suspension.FrequencyHz, 2.0f);
        EXPECT_EQ(wheel.MaxBrakeTorque, 900.0f);
        EXPECT_EQ(wheel.Along.Peak, 1.5f);
        EXPECT_FLOAT_EQ(wheel.MaxSteer, ToRadians(30.0f));
        EXPECT_FLOAT_EQ(wheel.Across.PeakSlip, ToRadians(5.0f));
        EXPECT_FLOAT_EQ(wheel.Across.SlidingSlip, ToRadians(25.0f));
    }
    EXPECT_EQ(car.Differentials[0].Ratio, 5.0f);
    EXPECT_EQ(car.Differentials[0].RightShare, 0.4f);
}

TEST(VehicleDefinition, AnAxleWithoutSpacingIsOneWheelInTheMiddle)
{
    const WheeledVehicleDesc motorcycle = Wheeled(R"({ "wheeled": { "max_lean": 45, "axles": [
        { "forward": 0.7, "height": 0, "spacing": 0, "steer": 30 },
        { "forward": -0.7, "height": 0, "spacing": 0, "drive": {} } ] } })");
    ASSERT_EQ(motorcycle.Wheels.size(), 2u);
    EXPECT_EQ(motorcycle.Wheels[1].Mount.Position.X, 0.0f);
    EXPECT_EQ(motorcycle.Differentials[0].LeftWheel, 1u);
    EXPECT_FALSE(motorcycle.Differentials[0].RightWheel.has_value());
}

TEST(VehicleDefinition, ATankHasTwoTracksAlike)
{
    const TrackedVehicleDesc tank = Tracked(R"({ "tracked": { "pivot_speed": 45, "inner_track_speed": 0.5, "tracks": {
        "height": -0.2, "spacing": 2, "wheels": [1.5, 0, -1.5], "driven_wheel": 2, "radius": 0.35, "brake": 800 } } })");
    ASSERT_EQ(tank.Left.Wheels.size(), 3u);
    ASSERT_EQ(tank.Right.Wheels.size(), 3u);
    EXPECT_EQ(tank.Left.Wheels[0].Position.X, -1.0f);
    EXPECT_EQ(tank.Right.Wheels[0].Position.X, 1.0f);
    for (const VehicleTrackDesc* track : { &tank.Left, &tank.Right })
    {
        EXPECT_EQ(track->DrivenWheel, 2u);
        EXPECT_EQ(track->MaxBrakeTorque, 800.0f);
        EXPECT_FLOAT_EQ(track->Wheels[2].Position.Dot(Vec3d::Forward()), -1.5f);
        EXPECT_EQ(track->Wheels[2].Radius, 0.35f);
    }
    EXPECT_FLOAT_EQ(tank.PivotSpeed, ToRadians(45.0f));
    EXPECT_EQ(tank.InnerTrackSpeed, 0.5f);
}

// 180 degrees written in a file is a hair over half a turn unless the two agree on what one is.
TEST(VehicleDefinition, AHalfTurnOfLeanIsNoLimit)
{
    EXPECT_EQ(ErrorOf(R"({ "wheeled": { "max_lean": 180, "axles": [
        { "forward": 0, "height": 0, "spacing": 1, "drive": {} } ] } })"), "");
}

TEST(VehicleDefinition, OneOfNoVehicleIsRefusedAndSaysWhy)
{
    const std::pair<std::string_view, std::string> refused[] = {
        { "{}", "either 'wheeled' or 'tracked'" },
        { R"({ "wheeled": { "axles": [] }, "tracked": { "tracks": { "height": 0, "spacing": 1, "wheels": [0] } } })",
          "either 'wheeled' or 'tracked'" },
        { R"({ "wheeled": { "axles": [ { "height": 0, "spacing": 1, "drive": {} } ] } })", "forward" },
        { R"({ "wheeled": { "axles": [ { "forward": 0, "height": 0, "spacing": 1, "wings": 2 } ] } })", "wings" },
        { R"({ "wheeled": { "axles": [ { "forward": 0, "height": 0, "spacing": 1 } ] } })",
          std::string(DescribeVehicleFault(VehicleFault::Differentials)) },
        { R"({ "wheeled": { "engine": { "min_rpm": 9000 }, "axles": [
            { "forward": 0, "height": 0, "spacing": 1, "drive": {} } ] } })",
          std::string(DescribeVehicleFault(VehicleFault::Engine)) },
        { R"({ "tracked": { "tracks": { "height": 0, "spacing": 1, "wheels": [0], "driven_wheel": 1 } } })",
          std::string(DescribeVehicleFault(VehicleFault::Track)) },
        { R"({ "tracked": { "tracks": { "height": 0, "spacing": 1, "wheels": [0], "driven_wheel": 4294967296 } } })",
          "driven_wheel" },
    };
    for (const auto& [data, reason] : refused)
        EXPECT_NE(ErrorOf(data).find(reason), std::string::npos) << data << "\n" << ErrorOf(data);
}
