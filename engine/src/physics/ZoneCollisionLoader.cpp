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

bool LoadZoneCollision(
    World& world,
    CollisionShapeCache& cache,
    const std::optional<SmapCollision>& collision,
    const std::string& cookedRoot,
    StoragePartitionId partition)
{
    std::vector<std::byte> bytes;
    if (!collision.has_value() || !ReadFileBytes(cookedRoot + "/" + collision->BlobPath, bytes) || bytes.empty())
        return false;
    const CollisionShapeHandle shape = cache.LoadBlob(bytes);
    if (!shape.IsValid())
        return false;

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
