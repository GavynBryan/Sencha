#pragma once

#include <ecs/EntityId.h>
#include <physics/PhysicsConstraintTypes.h>
#include <physics/VehicleFaults.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class DataAssetCache;
class Logger;
class PhysicsWorld;
class StoragePartitionSet;
class World;

// Makes a backend vehicle of every Vehicle whose body is here, drives it by its VehicleControls and keeps
// its VehicleState (docs/physics/vehicles.md, "Authoring one"). Runs after the bodies.
class VehicleBinding
{
public:
    explicit VehicleBinding(PhysicsWorld& world);
    ~VehicleBinding();

    VehicleBinding(const VehicleBinding&) = delete;
    VehicleBinding& operator=(const VehicleBinding&) = delete;

    void SyncToPhysics(World& world, const StoragePartitionSet& partitions);
    void SyncFromPhysics(World& world, const StoragePartitionSet& partitions);

    // As the last step left it; none for one that is not made.
    [[nodiscard]] std::optional<VehicleReading> Read(EntityId vehicle) const;
    [[nodiscard]] PhysicsConstraintId ConstraintOf(EntityId vehicle) const;
    [[nodiscard]] VehicleFault FaultOf(EntityId vehicle) const;

    void SetLog(Logger* log) { Log = log; }
    // Where definitions are read from. Must outlive this.
    void SetDataAssets(const DataAssetCache* assets) { DataAssets = assets; }

private:
    struct Record;
    struct SceneState;

    void RefreshPresent(const World& world, const StoragePartitionSet& partitions);
    void Examine(const World& world, Record& record);
    void Make(const World& world, Record& record);
    void Refuse(const World& world, Record& record, VehicleFault fault);
    void Restore(const World& world, const Record& record);
    void Keep(World& world, Record& record);
    void PlaceWheels(World& world, const StoragePartitionSet& partitions);
    void TellStray(const World& world, EntityId entity, std::uint32_t wheel);
    [[nodiscard]] const Record* MadeOf(EntityId vehicle) const;

    PhysicsWorld* Simulation;
    Logger* Log = nullptr;
    const DataAssetCache* DataAssets = nullptr;
    std::unique_ptr<SceneState> State;
    std::vector<Record> Records; // sorted by entity
    std::vector<EntityId> Present;
    bool MadeSome = false;
};
