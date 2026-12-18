#pragma once

#include <physics/VehicleTypes.h>

#include <cstdint>
#include <string_view>

// Why PhysicsWorld would refuse to make a vehicle.
enum class VehicleFault : uint8_t
{
    None,
    WheelCount,
    WheelMount,
    Suspension,
    Wheel,
    Grip,
    Engine,
    Gears,
    ShiftSpeeds,
    Differentials,
    Track,
    Lean,
};

// What is wrong with a description apart from its chassis, which PhysicsWorld::CanCarryVehicle answers for.
[[nodiscard]] VehicleFault FaultOf(const WheeledVehicleDesc& desc);
[[nodiscard]] VehicleFault FaultOf(const TrackedVehicleDesc& desc);

// A sentence for a log or a designer.
[[nodiscard]] std::string_view DescribeVehicleFault(VehicleFault fault);
