#pragma once

#include <physics/VehicleTypes.h>

#include <cstdint>
#include <string_view>

// Why there is no vehicle.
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
    Chassis,    // its body is not here, not dynamic, or already carries one
    Definition, // none that loaded
};

// Why PhysicsWorld would refuse a description, apart from its chassis, which PhysicsWorld::CanCarryVehicle
// answers for.
[[nodiscard]] VehicleFault FaultOf(const WheeledVehicleDesc& desc);
[[nodiscard]] VehicleFault FaultOf(const TrackedVehicleDesc& desc);

// A sentence for a log or a designer.
[[nodiscard]] std::string_view DescribeVehicleFault(VehicleFault fault);
