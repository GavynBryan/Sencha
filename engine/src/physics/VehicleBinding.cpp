#include <physics/VehicleBinding.h>

#include "AuthoredConstraints.h"
#include "DrawnBetweenTicks.h"
#include "EntityPose.h"

#include <assets/data/DataAssetCache.h>
#include <core/logging/Logger.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <physics/PhysicsWorld.h>
#include <physics/VehicleDefinition.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/Vehicle.h>
#include <physics/components/VehicleWheelVisual.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <utility>
#include <variant>

namespace
{
// A vehicle is made again when any of it changes.
struct MadeFrom
{
    PhysicsBodyId Chassis{};
    DataAssetHandle Definition{};
    std::uint64_t DefinitionVersion = 0;

    friend bool operator==(const MadeFrom&, const MadeFrom&) = default;
};

PhysicsConstraintId Add(PhysicsWorld& simulation, const WheeledVehicleDesc& desc)
{
    return simulation.AddWheeledVehicle(desc);
}
PhysicsConstraintId Add(PhysicsWorld& simulation, const TrackedVehicleDesc& desc)
{
    return simulation.AddTrackedVehicle(desc);
}
} // namespace

struct VehicleBinding::Record
{
    EntityId Entity;
    std::optional<MadeFrom> Seen{};
    PhysicsConstraintId Constraint{};
    VehicleFault Fault = VehicleFault::None;
    // Asleep, and kept as it fell asleep.
    bool IsSettled = false;
    VehicleReading Reading{};
};

struct VehicleBinding::SceneState
{
    explicit SceneState(World& world)
        : Commands(world)
        , Vehicles(world)
        , Wheels(world)
    {
    }

    CommandBuffer Commands;
    Query<With<Vehicle>> Vehicles;
    Query<::Read<VehicleWheelVisual>, ::Read<Parent>, ::Read<LocalTransform>> Wheels;
    StoragePartitionSet Partitions;
    std::uint64_t StructuralVersion = 0;
    bool IsCurrent = false;
    // Wheels that no vehicle has, this step and the last, so that each is told once.
    std::vector<EntityId> Stray;
    std::vector<EntityId> StrayBefore;
};

VehicleBinding::VehicleBinding(PhysicsWorld& world)
    : Simulation(&world)
{
}

VehicleBinding::~VehicleBinding()
{
    for (const Record& record : Records)
        Simulation->RemoveConstraint(record.Constraint);
}

void VehicleBinding::SyncToPhysics(World& world, const StoragePartitionSet& partitions)
{
    if (!world.IsRegistered<Vehicle>() || !world.IsRegistered<VehicleWheelVisual>()
        || !world.IsRegistered<PhysicsBodyLink>() || !world.IsRegistered<Parent>())
        return;
    if (State == nullptr)
        State = std::make_unique<SceneState>(world);

    RefreshPresent(world, partitions);
    const World& reader = world;
    for (Record& record : Records)
    {
        Examine(reader, record);
        if (const VehicleControls* controls = reader.TryGet<VehicleControls>(record.Entity))
            Simulation->ApplyVehicleControls(record.Constraint, *controls);
    }
    if (std::exchange(MadeSome, false))
        OrderRecordsBySaveIdentity(reader, *Simulation, Records);
}

void VehicleBinding::RefreshPresent(const World& world, const StoragePartitionSet& partitions)
{
    const std::uint64_t version = world.StructuralVersion(partitions);
    if (State->IsCurrent && State->StructuralVersion == version && State->Partitions == partitions)
        return;
    State->IsCurrent = true;
    State->StructuralVersion = version;
    State->Partitions = partitions;
    Present.clear();
    State->Vehicles.ForEachChunkIn(partitions, [&](auto& view) {
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Present.push_back(view.Entity(row));
    });
    if (!Present.empty() || !Records.empty())
        KeepRecordsOf(Present, Records, [&](const Record& gone) { Simulation->RemoveConstraint(gone.Constraint); });
}

void VehicleBinding::Examine(const World& world, Record& record)
{
    const PhysicsBodyLink* link = world.TryGet<PhysicsBodyLink>(record.Entity);
    MadeFrom now{ .Chassis = link != nullptr ? link->Body : PhysicsBodyId{},
                  .Definition = world.TryGet<Vehicle>(record.Entity)->Definition };
    now.DefinitionVersion = DataAssets != nullptr ? DataAssets->GetReloadVersion(now.Definition) : 0;
    if (record.Seen == now)
        return;
    record.Seen = now;
    record.IsSettled = false;
    Simulation->RemoveConstraint(record.Constraint);
    record.Constraint = {};
    // Another machine drives it.
    if (!Simulation->IsFollowed(now.Chassis))
        Make(world, record);
}

void VehicleBinding::Make(const World& world, Record& record)
{
    const VehicleDefinition* definition = DataAssets != nullptr
        ? DataAssets->TryGet<VehicleDefinition>(record.Seen->Definition, kVehicleDefinitionType)
        : nullptr;
    if (definition == nullptr)
        return Refuse(world, record, VehicleFault::Definition);
    if (!Simulation->CanCarryVehicle(record.Seen->Chassis))
        return Refuse(world, record, VehicleFault::Chassis);
    record.Fault = VehicleFault::None;
    record.Constraint = std::visit(
        [&](auto description) {
            description.Chassis = record.Seen->Chassis;
            return Add(*Simulation, description);
        },
        definition->Description);
    MadeSome = true;
    Restore(world, record);
}

void VehicleBinding::Refuse(const World& world, Record& record, VehicleFault fault)
{
    if (std::exchange(record.Fault, fault) != fault && Log != nullptr)
        Log->Error("Vehicle {} is not made. {}", EntityNameForLog(world, record.Entity), DescribeVehicleFault(fault));
}

void VehicleBinding::Restore(const World& world, const Record& record)
{
    const VehicleState* kept = world.TryGet<VehicleState>(record.Entity);
    if (kept == nullptr || !kept->Known || Simulation->RestoreVehicleState(record.Constraint, kept->Last))
        return;
    if (Log != nullptr)
        Log->Warn("Vehicle {} starts afresh: its definition has changed, and it could not be as it was left.",
                  EntityNameForLog(world, record.Entity));
}

void VehicleBinding::SyncFromPhysics(World& world, const StoragePartitionSet& partitions)
{
    if (State == nullptr)
        return;
    for (Record& record : Records)
        if (Simulation->IsConstraintValid(record.Constraint))
            Keep(world, record);
    PlaceWheels(world, partitions);
}

void VehicleBinding::Keep(World& world, Record& record)
{
    const bool isAwake = Simulation->IsBodyActive(record.Seen->Chassis);
    if (record.IsSettled && !isAwake)
        return;
    record.IsSettled = !isAwake;
    record.Reading = Simulation->ReadVehicle(record.Constraint);
    if (VehicleState* state = world.TryGet<VehicleState>(record.Entity))
        *state = { .Known = true, .Last = Simulation->SaveVehicleState(record.Constraint) };
}

void VehicleBinding::PlaceWheels(World& world, const StoragePartitionSet& partitions)
{
    const World& reader = world;
    std::swap(State->Stray, State->StrayBefore);
    State->Stray.clear();
    State->Wheels.ForEachChunkIn(partitions, [&](auto& view) {
        const auto visuals = view.template Read<VehicleWheelVisual>();
        const auto parents = view.template Read<Parent>();
        const auto locals = view.template Read<LocalTransform>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const Record* vehicle = MadeOf(parents[row].Entity);
            if (vehicle == nullptr ? reader.TryGet<Vehicle>(parents[row].Entity) == nullptr
                                   : visuals[row].Wheel >= vehicle->Reading.WheelCount)
                TellStray(reader, view.Entity(row), visuals[row].Wheel);
            if (vehicle == nullptr || visuals[row].Wheel >= vehicle->Reading.WheelCount)
                continue;
            const BodyTransform& wheel = vehicle->Reading.Wheels[visuals[row].Wheel].Pose;
            // A definition is in metres whatever its vehicle's scale, and a child is not.
            const Transform3f scaled({}, Quatf::Identity(), PlaceOf(reader, vehicle->Entity).Scale);
            Transform3f local = locals[row].Value;
            local.Position = scaled.InverseTransformPoint(wheel.Position);
            local.Rotation = wheel.Rotation;
            const EntityId entity = view.Entity(row);
            if (local != locals[row].Value)
                world.TryGet<LocalTransform>(entity)->Value = local;
            DrawBetweenTicks(reader, State->Commands, entity);
        }
    });
    State->Commands.Flush();
}

void VehicleBinding::TellStray(const World& world, EntityId entity, std::uint32_t wheel)
{
    State->Stray.push_back(entity);
    if (Log != nullptr && std::ranges::find(State->StrayBefore, entity) == State->StrayBefore.end())
        Log->Error("Wheel {} of {} is not drawn: its parent is no vehicle, or has no wheel of that number.", wheel,
                   EntityNameForLog(world, entity));
}

const VehicleBinding::Record* VehicleBinding::MadeOf(EntityId vehicle) const
{
    const std::size_t index = IndexOfRecord(Records, vehicle);
    return index < Records.size() && Simulation->IsConstraintValid(Records[index].Constraint) ? &Records[index]
                                                                                             : nullptr;
}

std::optional<VehicleReading> VehicleBinding::Read(EntityId vehicle) const
{
    const Record* made = MadeOf(vehicle);
    return made != nullptr ? std::optional(made->Reading) : std::nullopt;
}

PhysicsConstraintId VehicleBinding::ConstraintOf(EntityId vehicle) const
{
    const Record* made = MadeOf(vehicle);
    return made != nullptr ? made->Constraint : PhysicsConstraintId{};
}

VehicleFault VehicleBinding::FaultOf(EntityId vehicle) const
{
    const std::size_t index = IndexOfRecord(Records, vehicle);
    return index < Records.size() ? Records[index].Fault : VehicleFault::None;
}
