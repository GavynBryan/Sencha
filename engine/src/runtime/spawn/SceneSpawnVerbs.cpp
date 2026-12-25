#include <runtime/spawn/SceneSpawnVerbs.h>

#include <ecs/World.h>
#include <runtime/spawn/HeldSceneSpawns.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistableRef.h>
#include <world/identity/PersistentIdMint.h>
#include <world/transform/TransformComponents.h>
#include <zone/GainedSpawnRequests.h>
#include <zone/ZonePlacement.h>

namespace
{
struct SpawnPlace
{
    Transform3f Root = Transform3f::Identity();
    StoragePartitionId Partition;
};

SceneSpawnRefusal FindPlace(const World& world, EntityId at, SpawnPlace& place)
{
    const WorldTransform* stands = world.TryGetIfRegistered<WorldTransform>(at);
    if (stands == nullptr)
        return SceneSpawnRefusal::NoPlace;
    place.Root = Transform3f(stands->Value.Position, stands->Value.Rotation, Vec3d::One());
    const std::optional<StoragePartitionId> partition = ZonePartitionOf(world, at, place.Root.Position);
    if (!partition)
        return SceneSpawnRefusal::NoZone;
    place.Partition = *partition;
    return SceneSpawnRefusal::None;
}
} // namespace

const World& SceneSpawnOperations::AuthoredWorld() const { return Runtime->Entities(); }

VerbRefusal<SceneSpawnRefusal> SceneSpawnOperations::Spawn(const AssetRef& scene, EntityId at)
{
    World& world = Runtime->Entities();
    const AssetId source = Spawns->SceneOf(scene);
    if (!source.IsValid())
        return VerbAdmission::UnresolvedReference;
    SpawnPlace place;
    if (const SceneSpawnRefusal refused = FindPlace(world, at, place); refused != SceneSpawnRefusal::None)
        return refused;
    RequestGainedSpawn(world, { .Scope = Runtime->StateScopeOf(place.Partition),
                                .Partition = place.Partition,
                                .Id = MintRuntimePersistentId(world),
                                .Source = source,
                                .Root = place.Root,
                                .Patch = JsonValue(JsonValue::Object{}),
                                .New = true,
                                .AskedAtEntity = PersistableRefOf(world, at),
                                .Replicated = true });
    return SceneSpawnRefusal::None;
}

VerbRefusal<SceneSpawnRefusal> SceneSpawnOperations::Hold(const VerbInvocation& invocation, const AssetRef& scene,
                                                          EntityId at)
{
    const AssetId source = Spawns->SceneOf(scene);
    if (!source.IsValid())
        return VerbAdmission::UnresolvedReference;
    SpawnPlace place;
    const SceneSpawnRefusal refused = FindPlace(Runtime->Entities(), at, place);
    if (refused == SceneSpawnRefusal::None)
        Held->Take(invocation.Owner, source, place.Root, place.Partition);
    return refused;
}

VerbAdmission SceneSpawnOperations::LetGo(const VerbInvocation& invocation)
{
    Held->LetGo(invocation.Owner);
    return VerbAdmission::Accepted;
}

LeaseStanding SceneSpawnOperations::HoldStanding(const LeaseOwner& owner) const
{
    return Held->StandingOf(Runtime->Entities(), owner);
}
