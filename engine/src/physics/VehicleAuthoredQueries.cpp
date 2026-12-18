#include <physics/VehicleAuthoredQueries.h>

#include <physics/VehicleBinding.h>

std::optional<float> VehicleQueryOperations::Speed(EntityId vehicle) const
{
    const std::optional<VehicleReading> reading = Vehicles->Read(vehicle);
    return reading ? std::optional(reading->ForwardSpeed) : std::nullopt;
}

std::optional<std::int32_t> VehicleQueryOperations::Gear(EntityId vehicle) const
{
    const std::optional<VehicleReading> reading = Vehicles->Read(vehicle);
    return reading ? std::optional(reading->Gear) : std::nullopt;
}

std::optional<float> VehicleQueryOperations::EngineSpeed(EntityId vehicle) const
{
    const std::optional<VehicleReading> reading = Vehicles->Read(vehicle);
    return reading ? std::optional(reading->EngineRpm) : std::nullopt;
}
