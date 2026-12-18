#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <physics/components/Vehicle.h>

#include <cstdint>
#include <optional>

class VehicleBinding;
class World;

// How a vehicle is going, as the last step left it. None of them answers for a vehicle that is not made.
class VehicleQueryOperations
{
public:
    VehicleQueryOperations(const World& entities, const VehicleBinding& vehicles)
        : Entities(&entities)
        , Vehicles(&vehicles)
    {
    }

    SENCHA_QUERY("vehicle.speed")
    SENCHA_LABEL("Vehicle speed")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Metres a second forward over what its wheels stand on, below zero backward.")
    std::optional<float> Speed(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle) const;

    SENCHA_QUERY("vehicle.gear")
    SENCHA_LABEL("Vehicle gear")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("The gear it is in: 0 in neutral, below zero in reverse.")
    std::optional<std::int32_t> Gear(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle) const;

    SENCHA_QUERY("vehicle.engine_speed")
    SENCHA_LABEL("Engine speed")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Turns a minute.")
    std::optional<float> EngineSpeed(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    const World* Entities;
    const VehicleBinding* Vehicles;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/VehicleAuthoredQueries.sencha.h>
#endif
