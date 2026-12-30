#include <runtime/spawn/HeldSceneSpawns.h>

#include <app/GameContexts.h>
#include <ecs/World.h>
#include <net/NetSpawnPrefab.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <utility>

void HeldSceneSpawns::Take(const LeaseOwner& owner, AssetId scene, const Transform3f& root,
                           StoragePartitionId partition, const std::optional<GravityFrame>& gravity)
{
    LetGo(owner);
    Held.push_back({ .Owner = owner,
                     .Scene = scene,
                     .Spawn = Spawns.RequestSpawn(scene, root, partition),
                     .Partition = partition,
                     .Gravity = gravity });
}

void HeldSceneSpawns::LetGo(const LeaseOwner& owner)
{
    std::erase_if(Held, [&](const Spawned& spawned) {
        if (spawned.Owner != owner)
            return false;
        (void)Spawns.RequestDespawn(spawned.Spawn);
        return true;
    });
}

LeaseStanding HeldSceneSpawns::StandingOf(const World& world, const LeaseOwner& owner) const
{
    const auto held = std::ranges::find(Held, owner, &Spawned::Owner);
    if (held == Held.end())
        return LeaseStanding::Completed;
    if (std::ranges::any_of(held->Roots, [&](EntityId root) { return world.IsAlive(root); }))
        return LeaseStanding::Held;
    if (held->Unloaded)
        return LeaseStanding::Failed;
    if (held->Published)
        return LeaseStanding::Completed;
    const SceneSpawnStatus status = Spawns.Status(held->Spawn);
    return status == SceneSpawnStatus::Pending || status == SceneSpawnStatus::Live ? LeaseStanding::Held
                                                                                   : LeaseStanding::Failed;
}

void HeldSceneSpawns::SettleIfPublished(World& world, Spawned& spawned) const
{
    if (spawned.Published || Spawns.Status(spawned.Spawn) != SceneSpawnStatus::Live)
        return;
    spawned.Published = true;
    for (const EntityId entity : Spawns.Entities(spawned.Spawn))
        if (std::as_const(world).TryGetIfRegistered<Parent>(entity) == nullptr)
            spawned.Roots.push_back(entity);
    // Not in a patch, as scene.spawn's is: that is for a scene with one root. Nothing has stepped them yet.
    if (spawned.Gravity)
        for (const EntityId root : spawned.Roots)
            InheritGravityFrame(world, root, *spawned.Gravity);
    // A client is told of a spawn by its one root, so a scene with several stays on the authority.
    if (spawned.Roots.size() == 1)
        ReplicateSpawnedPrefab(world, spawned.Roots.front(), spawned.Scene);
}

void HeldSceneSpawns::FixedLogic(FixedLogicContext& context)
{
    for (Spawned& spawned : Held)
        SettleIfPublished(context.Entities, spawned);
}

void HeldSceneSpawns::ZoneResidency(ZoneResidencyContext& context)
{
    World& world = context.Entities;
    for (const ZoneResidencyChange& change : context.Changes)
    {
        if (change.Kind != ZoneResidencyChangeKind::Detaching)
            continue;
        for (Spawned& spawned : Held)
        {
            SettleIfPublished(world, spawned);
            const bool stillToCome = !spawned.Published && spawned.Partition == change.Partition;
            const bool takesSome = std::ranges::any_of(spawned.Roots, [&](EntityId root) {
                return world.IsAlive(root) && world.GetEntityPartition(root) == change.Partition;
            });
            if (stillToCome)
                (void)Spawns.RequestDespawn(spawned.Spawn);
            spawned.Unloaded = spawned.Unloaded || stillToCome || takesSome;
        }
    }
}
