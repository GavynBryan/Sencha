#include <physics/ZoneCollisionLoader.h>

#include <core/io/FileBytes.h>

#include <cstddef>
#include <vector>

#include <ecs/ArchetypeSignature.h>
#include <ecs/World.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShapeCache.h>
#include <physics/components/Collider.h>
#include <world/transform/TransformComponents.h>

int LoadZoneCollision(
    World& world,
    CollisionShapeCache& cache,
    std::span<const SmapCollisionCell> cells,
    const std::string& cookedRoot,
    StoragePartitionId partition)
{
    if (cells.empty())
        return 0;

    ArchetypeSignature colliderSignature;
    colliderSignature.set(world.GetComponentId<LocalTransform>());
    colliderSignature.set(world.GetComponentId<Collider>());

    std::vector<CollisionShapeCache::Part> parts;
    Vec3d origin = Vec3d::Zero();
    for (const SmapCollisionCell& cell : cells)
    {
        std::vector<std::byte> bytes;
        if (!ReadFileBytes(cookedRoot + "/" + cell.BlobPath, bytes)
            || bytes.empty())
            continue;

        const CollisionShapeHandle handle = cache.LoadBlob(bytes);
        if (!handle.IsValid())
            continue;
        if (parts.empty())
            origin = cell.Origin;
        parts.push_back({ handle, cell.Origin - origin });
    }
    const CollisionShapeHandle joined = cache.Join(parts);
    for (const CollisionShapeCache::Part& part : parts)
        cache.Release(part.Shape);
    if (!joined.IsValid())
        return 0;

    Transform3f transform;
    transform.Position = origin;
    const EntityId entity = world.CreateEntityWithSignature(partition, colliderSignature);
    *world.TryGet<LocalTransform>(entity) = LocalTransform{ transform };
    Collider collider;
    collider.Mesh = joined;
    *world.TryGet<Collider>(entity) = collider;
    return static_cast<int>(parts.size());
}
