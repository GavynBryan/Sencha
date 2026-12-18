#pragma once

#include <assets/data/DataAssetTypeRegistry.h>
#include <core/metadata/DataSchema.h>
#include <physics/VehicleTypes.h>

#include <string_view>
#include <variant>

inline constexpr std::string_view kVehicleDefinitionType = "physics.vehicle";

// What every vehicle that names it is made of (docs/physics/vehicles.md, "Authoring one"). It has no
// chassis, which each of them brings. One that loaded has no VehicleFault.
struct VehicleDefinition
{
    std::variant<WheeledVehicleDesc, TrackedVehicleDesc> Description{};
};

[[nodiscard]] const DataSchema& VehicleDefinitionSchema();
[[nodiscard]] DataAssetCompileResult CompileVehicleDefinition(const JsonValue& data);
void RegisterVehicleDefinitionData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
