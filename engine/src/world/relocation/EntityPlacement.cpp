#include <world/relocation/EntityPlacement.h>

#include <ecs/World.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/ZonePlacement.h>

#include <cassert>

void PlacementMirrors::Register(void* context, PlacementMirrorFn mirror)
{
    assert(mirror != nullptr);
    Entries.push_back(Entry{ context, mirror });
}

void PlacementMirrors::Mirror(World& world, EntityId entity, const Vec3d& position) const
{
    for (const Entry& entry : Entries)
        entry.Fn(entry.Context, world, entity, position);
}

PlacementOutcome PlaceEntity(World& world, EntityId root, const Vec3d& position)
{
    if (!world.IsAlive(root))
        return PlacementOutcome::Gone;
    if (world.IsRegistered<Parent>() && world.HasComponent<Parent>(root))
        return PlacementOutcome::Parented;
    LocalTransform* local = world.IsRegistered<LocalTransform>() ? world.TryGet<LocalTransform>(root) : nullptr;
    if (local == nullptr)
        return PlacementOutcome::NoTransform;

    local->Value.Position = position;
    if (WorldTransform* placed = world.TryGet<WorldTransform>(root))
        placed->Value.Position = position;
    RequestTransformHistorySnap(world, root);
    if (const PlacementMirrors* mirrors = world.TryGetResource<PlacementMirrors>())
        mirrors->Mirror(world, root, position);
    if (const ZonePlacement* zones = world.TryGetResource<ZonePlacement>(); zones != nullptr && zones->RelocateFocusFollowing)
        zones->RelocateFocusFollowing(root, position);
    return PlacementOutcome::Placed;
}
