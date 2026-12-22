#include <physics/ZoneCollisionLoader.h>

#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <cstddef>
#include <vector>

#include <ecs/ArchetypeSignature.h>
#include <ecs/World.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShapeCache.h>
#include <physics/components/Collider.h>
#include <world/transform/TransformComponents.h>

namespace
{
std::vector<GameplayTagId> TagsOf(const std::vector<std::string>& surfaces, const World& world, Logger& log)
{
    const auto* registry = world.TryGetResource<GameplayTagRegistry>();
    std::vector<GameplayTagId> tags;
    tags.reserve(surfaces.size());
    for (const std::string& surface : surfaces)
    {
        tags.push_back(registry != nullptr ? registry->FindTag(surface) : GameplayTagId{});
        if (!surface.empty() && !tags.back().IsValid())
            log.Warn("level: no gameplay tag '{}' is declared, so what is made of it reports no surface", surface);
    }
    return tags;
}
} // namespace

bool LoadZoneCollision(
    World& world,
    CollisionShapeCache& cache,
    const std::optional<SmapCollision>& collision,
    const std::string& cookedRoot,
    Logger& log,
    StoragePartitionId partition)
{
    std::vector<std::byte> bytes;
    if (!collision.has_value() || !ReadFileBytes(cookedRoot + "/" + collision->BlobPath, bytes) || bytes.empty())
        return false;
    const CollisionShapeHandle shape = cache.LoadBlob(bytes, TagsOf(collision->Surfaces, world, log));
    if (!shape.IsValid())
    {
        log.Error("Zone collision '{}' cannot be used: cook the level again", collision->BlobPath);
        return false;
    }

    ArchetypeSignature colliderSignature;
    colliderSignature.set(world.GetComponentId<LocalTransform>());
    colliderSignature.set(world.GetComponentId<Collider>());
    Transform3f transform;
    transform.Position = collision->Origin;
    const EntityId entity = world.CreateEntityWithSignature(partition, colliderSignature);
    *world.TryGet<LocalTransform>(entity) = LocalTransform{ transform };
    Collider collider;
    collider.Mesh = shape;
    *world.TryGet<Collider>(entity) = collider;
    return true;
}
