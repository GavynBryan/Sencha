#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <physics/PhysicsTypes.h>

class PhysicsWorld;
class StoragePartitionSet;
class World;

inline uint64_t PackEntity(EntityId entity)
{
    return (static_cast<uint64_t>(entity.Generation) << 32)
        | static_cast<uint64_t>(entity.Index);
}

// No entity has generation 0, so a body left at BodyDesc's default unpacks to none.
inline EntityId UnpackEntity(uint64_t value)
{
    const auto generation = static_cast<uint32_t>(value >> 32);
    return generation == 0 ? EntityId{} : EntityId{ static_cast<uint32_t>(value & 0xffffffffu), generation };
}

// Simulation-wide ECS-to-body bridge. One instance owns every backend rigid
// body for the unified runtime World. Storage partitions control backend
// residency; they are not separate scenes or separate binding owners.
class RigidBodyBinding
{
public:
    explicit RigidBodyBinding(PhysicsWorld& world);
    ~RigidBodyBinding();

    RigidBodyBinding(const RigidBodyBinding&) = delete;
    RigidBodyBinding& operator=(const RigidBodyBinding&) = delete;

    // Makes, changes and removes bodies until they match the partitions' colliders. SyncToPhysics
    // begins with it; call it alone for what reads bodies between ticks.
    void SyncBodies(World& world, const StoragePartitionSet& partitions);
    // `dt` is the step this feeds: a kinematic body moves to its entity's pose
    // over it, unless the entity was placed there this tick.
    void SyncToPhysics(
        World& world,
        const StoragePartitionSet& partitions,
        float dt);
    void SyncFromPhysics(
        World& world,
        const StoragePartitionSet& partitions);

    // Final owner-thread residency action for one partition. Dynamic state is
    // captured before bodies are removed and PhysicsBodyLink components are
    // stripped, so re-entry recreates from component-authoritative state.
    void EvictPartition(
        World& world,
        StoragePartitionId partition);
    void EvictAll(World& world);

    [[nodiscard]] size_t BodyCount() const;
    // The partitions whose colliders have bodies here: the last sync's, less those evicted since.
    [[nodiscard]] const StoragePartitionSet& HeldPartitions() const;
    // Whether the last sync gave the partition's colliders their bodies and it has not been evicted since.
    [[nodiscard]] bool HoldsBodiesOf(StoragePartitionId partition) const;
    // Changes whenever a body is made or removed here, and not otherwise.
    [[nodiscard]] uint64_t BodySetVersion() const { return BodySetChanges; }
    [[nodiscard]] uint64_t ReconcilePasses() const
    {
        return ReconcileCount;
    }

private:
    struct BodyRecord;
    struct SceneState;
    // What decides which bodies are followed here (physics/BodyFollowing.h).
    struct Hands
    {
        bool HasAuthority = true;
        EntityId Predicted{};

        friend bool operator==(const Hands&, const Hands&) = default;
    };

    bool Ready(const World& world) const;
    SceneState& EnsureState(World& world);
    [[nodiscard]] static Hands HandsNow(const World& world);
    void CollectColliders(const StoragePartitionSet& partitions);
    void CollectChanged(const StoragePartitionSet& partitions);
    void CollectChangedMoving(const StoragePartitionSet& partitions);
    void MatchTouched(World& world);
    void MakeBody(const World& world, EntityId entity);
    void MatchBody(World& world, BodyRecord& record);
    void MakeAgain(World& world, BodyRecord& record, BodyMotion before);
    template <typename Leaves>
    void ReleaseWhere(World& world, const Leaves& leaves);

    PhysicsWorld* Simulation;
    std::vector<BodyRecord> Owned; // by entity
    std::unique_ptr<SceneState> State;
    uint64_t LastStructuralVersion = 0;
    Hands LastHands{};
    uint64_t ReconcileCount = 0;
    uint64_t BodySetChanges = 0;
};
