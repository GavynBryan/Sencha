#pragma once

#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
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

    // After the bodies' own sync and before the step. `bodySet` is `RigidBodyBinding::BodySetVersion()`: when it
    // changes, an end's body may have been made or removed, so every joint is looked at again.
    void SyncToPhysics(World& world, const StoragePartitionSet& partitions, std::uint64_t bodySet);
    // After the step: the joints it broke say so in their component.
    void SyncFromPhysics(World& world);

    // Drives `joint` over its authored motor until `owner` lets go. The latest to take it drives it, and an earlier
    // one drives again once that lets go. Never written to the component, which a save keeps.
    void HoldMotor(EntityId joint, const LeaseOwner& owner, const JointMotor& motor);
    void LetMotorGo(const LeaseOwner& owner);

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
    struct MotorHold
    {
        EntityId Joint;
        LeaseOwner Owner;
        JointMotor Motor;
    };

    void RefreshPresent(const StoragePartitionSet& partitions);
    void CollectChanged(const StoragePartitionSet& partitions);
    void ExamineStructural(World& world, const StoragePartitionSet& partitions, std::uint64_t bodySet);
    void ExamineChanged(World& world, const StoragePartitionSet& partitions);
    void Examine(World& world, Record& record);
    void NameEnds(World& world, EntityId joint);
    void Make(const World& world, Record& record);
    void Release(Record& record);
    void DriveMotor(EntityId joint);
    void DriveMotor(const Record& record);
    void Refuse(const World& world, Record& record, JointFault fault);
    void HoldApart(Record& record);
    // Records.size() when there is none.
    [[nodiscard]] std::size_t IndexOf(EntityId joint) const;

    PhysicsWorld* Simulation;
    Logger* Log = nullptr;
    std::unique_ptr<SceneState> State;
    std::vector<Record> Records; // sorted by entity
    std::vector<MotorHold> MotorHolds; // in the order taken
    std::vector<EntityId> Present;
    std::vector<EntityId> Touched;
    std::vector<EntityId> BrokenLast;
    // How many joints hold a pair of bodies apart, by both ids.
    std::unordered_map<std::uint64_t, std::uint32_t> HeldApart;
    std::uint64_t ExaminedCount = 0;
    bool MadeSome = false;
};
