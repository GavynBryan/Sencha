#pragma once

#include <ecs/EntityId.h>
#include <physics/JointFaults.h>
#include <physics/PhysicsConstraintTypes.h>
#include <physics/components/PhysicsJoint.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

class Logger;
class PhysicsWorld;
class StoragePartitionSet;
class World;

// Makes a backend joint of every PhysicsJoint whose ends are here, and takes it away when
// one is not (docs/physics/rigid-bodies.md, "Authored joints"). Runs after the bodies.
class JointBinding
{
public:
    explicit JointBinding(PhysicsWorld& world);
    ~JointBinding();

    JointBinding(const JointBinding&) = delete;
    JointBinding& operator=(const JointBinding&) = delete;

    // After the bodies' own sync and before the step.
    void SyncToPhysics(World& world, const StoragePartitionSet& partitions);
    // After the step: the joints it broke say so in their component.
    void SyncFromPhysics(World& world);

    // The joints that broke since the last sync, by the step or by another hand. Valid until
    // the next sync.
    [[nodiscard]] std::span<const EntityId> Broken() const { return BrokenLast; }
    // Radians or metres; none for a joint that is not made or has no such reading.
    [[nodiscard]] std::optional<float> PositionOf(EntityId joint) const;
    [[nodiscard]] PhysicsConstraintId ConstraintOf(EntityId joint) const;
    [[nodiscard]] JointFault FaultOf(EntityId joint) const;
    // Joints looked at since the start; unchanged by a tick in which nothing changed.
    [[nodiscard]] std::uint64_t Examined() const { return ExaminedCount; }

    void SetLog(Logger* log) { Log = log; }

private:
    struct Ends;
    struct Record;
    struct SceneState;

    void ReconcileAll(World& world, const StoragePartitionSet& partitions);
    void ExamineChanged(World& world, const StoragePartitionSet& partitions);
    void Examine(World& world, Record& record);
    void Make(const World& world, Record& record);
    void Release(Record& record);
    void Refuse(const World& world, Record& record, JointFault fault);
    void HoldApart(Record& record);
    // Records.size() when there is none.
    [[nodiscard]] std::size_t IndexOf(EntityId joint) const;

    PhysicsWorld* Simulation;
    Logger* Log = nullptr;
    std::unique_ptr<SceneState> State;
    std::vector<Record> Records; // sorted by entity
    std::vector<EntityId> Present;
    std::vector<EntityId> BrokenLast;
    // How many joints hold a pair of bodies apart, by both ids.
    std::unordered_map<std::uint64_t, std::uint32_t> HeldApart;
    std::uint64_t ExaminedCount = 0;
};
