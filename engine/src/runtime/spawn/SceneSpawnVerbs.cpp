#include <runtime/spawn/SceneSpawnVerbs.h>

#include <ecs/World.h>
#include <runtime/spawn/HeldSceneSpawns.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <world/GravityFrame.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistableRef.h>
#include <world/identity/PersistentIdMint.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformComponents.h>
#include <zone/GainedSpawnRequests.h>
#include <zone/OwnedRay.h>

#include <optional>
#include <utility>

namespace
{
struct SpawnPlace
{
    Transform3f Root = Transform3f::Identity();
    StoragePartitionId Partition;
    // None at an entity with no gravity of its own, such as a marker: the scene keeps what it authors.
    std::optional<GravityFrame> Gravity{};
};

SceneSpawnRefusal FindPlace(const World& world, const LocalCollisionSets* sets, EntityId at, SpawnPlace& place)
{
    const WorldTransform* stands = world.TryGetIfRegistered<WorldTransform>(at);
    if (stands == nullptr)
        return SceneSpawnRefusal::NoPlace;
    const PlaceFromOwner found =
        PlaceFromOwnerAt(world, at, Transform3f(stands->Value.Position, stands->Value.Rotation, Vec3d::One()), sets);
    if (!found.Zone)
        return SceneSpawnRefusal::NoZone;
    place.Root = found.Pose;
    place.Partition = *found.Zone;
    const bool hasOwnGravity =
        world.TryGetIfRegistered<GravityFrame>(PresentationRootOf(world, at)) != nullptr;
    if (hasOwnGravity || !FallsAsTheWorldDoes(found.GravityFrame))
        place.Gravity = found.GravityFrame;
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
    if (const SceneSpawnRefusal refused = FindPlace(world, Sets, at, place); refused != SceneSpawnRefusal::None)
        return refused;
    JsonValue patch(JsonValue::Object{});
    if (place.Gravity)
        SetSpawnedRootGravity(patch, *place.Gravity);
    RequestGainedSpawn(world, { .Scope = Runtime->StateScopeOf(place.Partition),
                                .Partition = place.Partition,
                                .Id = MintRuntimePersistentId(world),
                                .Source = source,
                                .Root = place.Root,
                                .Patch = std::move(patch),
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
    const SceneSpawnRefusal refused = FindPlace(Runtime->Entities(), Sets, at, place);
    if (refused == SceneSpawnRefusal::None)
        Held->Take(invocation.Owner, source, place.Root, place.Partition, place.Gravity);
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
