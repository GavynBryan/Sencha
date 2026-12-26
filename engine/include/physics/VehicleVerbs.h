#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbResult.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <physics/components/Vehicle.h>

#include <array>
#include <cstdint>
#include <optional>

class PhysicsWorld;
class VehicleBinding;
class World;

enum class VehicleFlipRefusal : std::uint8_t
{
    None,
    NotMade,
    Weightless,
};

template <>
struct EnumSchema<VehicleFlipRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ VehicleFlipRefusal::None, "none" },
        EnumValue{ VehicleFlipRefusal::NotMade, "not_made", "Not made", "It has no vehicle in the physics world." },
        EnumValue{ VehicleFlipRefusal::Weightless, "weightless", "Weightless", "Where nothing falls, nothing is upright." },
    };
};

// The queries tell how a vehicle is going, as the last step left it, and have no answer for one that is not made.
class VehicleOperations
{
public:
    VehicleOperations(const World& entities, const VehicleBinding& vehicles, PhysicsWorld& physics)
        : Entities(&entities)
        , Vehicles(&vehicles)
        , Physics(&physics)
    {
    }

    SENCHA_VERB("vehicle.flip_upright")
    SENCHA_LABEL("Flip upright")
    SENCHA_PHRASE("Flip {vehicle} upright")
    SENCHA_CATEGORY("Physics")
    SENCHA_REFUSES("not_made,weightless")
    SENCHA_DESCRIPTION("Tosses a vehicle that has rolled over, so that it turns in the air and lands on its wheels.")
    VerbRefusal<VehicleFlipRefusal> FlipUpright(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle);

    SENCHA_QUERY("vehicle.speed")
    SENCHA_LABEL("Vehicle speed")
    SENCHA_PHRASE("{vehicle}'s speed")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Metres a second forward over what its wheels stand on, below zero backward.")
    std::optional<float> Speed(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle) const;

    SENCHA_QUERY("vehicle.gear")
    SENCHA_LABEL("Vehicle gear")
    SENCHA_PHRASE("{vehicle}'s gear")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("The gear it is in: 0 in neutral, below zero in reverse.")
    std::optional<std::int32_t> Gear(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle) const;

    SENCHA_QUERY("vehicle.engine_speed")
    SENCHA_LABEL("Engine speed")
    SENCHA_PHRASE("{vehicle}'s engine speed")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Turns a minute.")
    std::optional<float> EngineSpeed(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle) const;

    SENCHA_QUERY("vehicle.lean")
    SENCHA_LABEL("Vehicle lean")
    SENCHA_PHRASE("{vehicle}'s lean")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("Degrees from upright: 90 on its side and 180 on its back.")
    std::optional<float> Lean(SENCHA_TARGET("vehicle", Vehicle) SENCHA_LABEL("Vehicle") EntityId vehicle) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    const World* Entities;
    const VehicleBinding* Vehicles;
    PhysicsWorld* Physics;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/VehicleVerbs.sencha.h>
#endif
