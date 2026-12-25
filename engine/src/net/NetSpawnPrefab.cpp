#include <net/NetSpawnPrefab.h>

#include <ecs/World.h>
#include <net/NetReplicationComponents.h>
#include <world/scene/SceneInstance.h>

void NameNetSpawnPrefab(World& world, EntityId root, AssetId scene)
{
    if (!world.HasComponent<NetSpawnPrefab>(root))
        world.AddComponent<NetSpawnPrefab>(root, NetSpawnPrefab{ .Scene = scene });
}

void ReplicateSpawnedPrefab(World& world, EntityId root, AssetId scene)
{
    if (!world.HasComponent<NetReplicated>(root))
        world.AddComponent<NetReplicated>(root, NetReplicated{});
    NameNetSpawnPrefab(world, root, scene);
}

bool NameNetSpawnPrefabOf(World& world, EntityId root)
{
    const SceneInstance* group = world.IsRegistered<SceneInstance>() ? world.TryGet<SceneInstance>(root) : nullptr;
    if (group == nullptr || !group->Source.IsValid())
        return false;
    NameNetSpawnPrefab(world, root, group->Source);
    return true;
}
