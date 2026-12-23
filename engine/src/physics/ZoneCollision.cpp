#include <physics/ZoneCollision.h>

#include <core/logging/Logger.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <ecs/ArchetypeSignature.h>
#include <ecs/World.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShapeCache.h>
#include <physics/components/Collider.h>
#include <world/scene/SmapFormat.h>
#include <world/transform/TransformComponents.h>

#include <string>
#include <vector>

namespace
{
std::vector<GameplayTagId> TagsOf(const std::vector<std::string>& surfaces, const World& world, Logger& log)
{
    std::vector<GameplayTagId> tags = FindTags(world.TryGetResource<GameplayTagRegistry>(), surfaces);
    for (std::size_t i = 0; i < surfaces.size(); ++i)
        if (!surfaces[i].empty() && !tags[i].IsValid())
            log.Warn("level: no gameplay tag '{}' is declared, so what is made of it reports no surface", surfaces[i]);
    return tags;
}
} // namespace

CollisionShapeLease::~CollisionShapeLease()
{
    if (Cache != nullptr)
        Cache->Release(Shape);
}

ZoneCollision AttachZoneCollision(World& world, CollisionShapeCache& cache, const SmapCollision& placed,
                                  std::span<const std::byte> shape, Logger& log, StoragePartitionId partition)
{
    const CollisionShapeHandle restored = cache.LoadBlob(shape, TagsOf(placed.Surfaces, world, log));
    if (!restored.IsValid())
    {
        log.Error("Zone collision '{}' cannot be used: cook the level again", placed.Shape.Path);
        return {};
    }

    ArchetypeSignature colliderSignature;
    colliderSignature.set(world.GetComponentId<LocalTransform>());
    colliderSignature.set(world.GetComponentId<Collider>());
    Transform3f transform;
    transform.Position = placed.Origin;
    const EntityId entity = world.CreateEntityWithSignature(partition, colliderSignature);
    *world.TryGet<LocalTransform>(entity) = LocalTransform{ transform };
    Collider collider;
    collider.Mesh = restored;
    *world.TryGet<Collider>(entity) = collider;
    return ZoneCollision{ entity, CollisionShapeLease(cache, restored) };
}
