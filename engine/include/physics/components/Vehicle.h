#pragma once

#include <assets/data/DataAssetHandle.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <physics/VehicleDefinition.h>
#include <physics/components/VehicleControls.h>
#include <physics/components/VehicleState.h>
#include <world/ComponentAssetOwnership.h>

#include <tuple>

// Makes a vehicle of this entity's dynamic body: docs/physics/vehicles.md, "Authoring one".
struct SENCHA_COMPONENT("sencha.physics.vehicle")
       SENCHA_SCHEMA("Vehicle")
       SENCHA_SCENE_CHUNK("VHCL")
Vehicle
{
    SENCHA_FIELD("definition")
    SENCHA_DATA_ASSET(kVehicleDefinitionType)
    SENCHA_LABEL("Definition")
    SENCHA_TOOLTIP("Its wheels or tracks, engine and gears. Many vehicles can share one. The entity also needs a collider and a dynamic rigid body, which are the chassis.")
    DataAssetHandle Definition{};
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/Vehicle.sencha.h>
#endif

template <>
struct ComponentTraits<Vehicle> : SchemaAssetOwnership<Vehicle>
{
    using DerivedComponents = std::tuple<VehicleControls, VehicleState>;
};
