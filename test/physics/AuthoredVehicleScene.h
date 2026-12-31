#pragma once

#include "AuthoredJointScene.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/AssetStoreTable.h>
#include <core/json/JsonParser.h>
#include <physics/VehicleBinding.h>
#include <physics/VehicleDefinition.h>
#include <physics/components/Vehicle.h>
#include <physics/components/VehicleWheelVisual.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>

#include <memory>
#include <string>
#include <string_view>

// A car and a tank as data says them: the same as VehicleScene makes by hand.
inline constexpr std::string_view kCarData = R"({ "wheeled": { "axles": [
    { "forward": 1.4, "height": -0.2, "spacing": 1.6, "steer": 28.6478898 },
    { "forward": -1.4, "height": -0.2, "spacing": 1.6, "handbrake": 4000, "drive": {} } ] } })";
inline constexpr std::string_view kTankData = R"({ "tracked": { "tracks": {
    "height": -0.2, "spacing": 1.6, "wheels": [1.5, 0.5, -0.5, -1.5] } } })";

// Vehicles as a level places them, on a wide floor, with the definitions they name.
template <typename Scene>
class WithVehicles : public Scene
{
public:
    static constexpr std::string_view kCar = "asset://vehicles/car.sdata";
    static constexpr std::string_view kTank = "asset://vehicles/tank.sdata";
    static constexpr float kRide = 0.874f;
    using Scene::At;
    using Scene::Entities;
    using Scene::kHere;
    using Scene::Place;
    using Scene::Reader;
    using Scene::Simulation;
    using Scene::Solid;
    using Scene::Step;

    WithVehicles()
        : Content(this->Logging, this->Serializers)
    {
        this->Context.Assets = &Content.Assets;
        Entities().SetResource(Content.Assets.Stores());
        Step.SetDataAssets(&Content.DataAssets);
        Define(kCar, kCarData);
        Define(kTank, kTankData);
        Floor = Solid(At(Vec3d(0.0f, -0.5f, 0.0f)), Vec3d(500.0f, 0.5f, 500.0f), std::nullopt);
        Entities().template TryGet<Collider>(Floor)->Friction = 1.0f;
    }

    // The caches go before the base's World, so its teardown must not reach them.
    ~WithVehicles() override { Entities().SetResource(AssetStoreTable{}); }

    static std::shared_ptr<const VehicleDefinition> Compiled(std::string_view data)
    {
        const DataAssetCompileResult result = CompileVehicleDefinition(*JsonParse(data));
        EXPECT_TRUE(result.Error.empty()) << result.Error;
        return std::static_pointer_cast<const VehicleDefinition>(result.Value);
    }
    void Define(std::string_view path, std::string_view data)
    {
        AssetRecord record;
        record.Path = std::string(path);
        record.Type = AssetType::Data;
        record.SourceKind = AssetSourceKind::File;
        (void)Content.Registry.Register(record);
        (void)Content.DataAssets.Register(path, std::string(kVehicleDefinitionType), Compiled(data));
    }
    void Redefine(std::string_view path, std::string_view data)
    {
        EXPECT_TRUE(Content.DataAssets.ReloadInPlace(path, kVehicleDefinitionType, Compiled(data)));
    }

    EntityId Drivable(std::string_view definition, const Transform3f& pose, StoragePartitionId partition = kHere)
    {
        const EntityId entity = Solid(pose, Vec3d(0.9f, 0.3f, 2.0f), BodyMotion::Dynamic, partition);
        Entities().template TryGet<RigidBody>(entity)->Mass = 1500.0f;
        Entities().template AddComponent<Vehicle>(entity, Vehicle{ Content.DataAssets.Find(definition) });
        return entity;
    }
    EntityId Drivable(std::string_view definition = kCar, const Vec3d& position = Vec3d(0.0f, kRide, 0.0f),
                      StoragePartitionId partition = kHere)
    {
        return Drivable(definition, At(position), partition);
    }

    EntityId WheelOf(EntityId vehicle, std::uint32_t wheel)
    {
        const EntityId visual = Place(Transform3f::Identity(), Reader().GetEntityPartition(vehicle));
        Entities().template AddComponent<Parent>(visual, { vehicle });
        Entities().template AddComponent<VehicleWheelVisual>(visual, { wheel });
        return visual;
    }

    void Steer(EntityId vehicle, const VehicleControls& controls)
    {
        *Entities().template TryGet<VehicleControls>(vehicle) = controls;
    }
    const VehicleState& StateOf(EntityId vehicle) { return *Reader().template TryGet<VehicleState>(vehicle); }
    const VehicleBinding& Vehicles() { return Step.GetVehicles(); }
    bool IsDriven(EntityId vehicle) { return Simulation().IsConstraintValid(Vehicles().ConstraintOf(vehicle)); }

    RuntimeAssets Content;
    EntityId Floor;
};

using AuthoredVehicleScene = WithVehicles<AuthoredJointScene>;
