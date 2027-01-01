#include <runtime/spawn/NetPrefabSpawner.h>
#include <runtime/spawn/SceneSpawnOverlay.h>

#include <assets/runtime/AssetPreloader.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/scene/SceneCache.h>
#include <assets/scene/ScenePackageBuild.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <world/SimulationAuthority.h>
#include <world/build/EntityBuildPackage.h>
#include <world/scene/SceneInstanceGroup.h>
#include <world/scene/SceneInstanceIndex.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/SceneSerializationContext.h>
#include <zone/ZonePackageImporter.h>

#include "SpawnGroupStamp.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

NetPrefabSpawner::NetPrefabSpawner(const WorldComponentSchema& schema,
                                   const ComponentSerializerRegistry& serializers,
                                   LoggingProvider& logging)
    : Schema(schema)
    , Serializers(serializers)
    , Logging(logging)
{
}

NetPrefabSpawner::~NetPrefabSpawner() = default;

void NetPrefabSpawner::ConnectAssets(AssetSystem* assets, SceneCache* scenes)
{
    Resident.clear();
    Refused.clear();

    Assets = assets;
    Scenes = scenes;
    SceneContext = assets != nullptr
        ? std::make_unique<SceneSerializationContext>(Logging, assets)
        : nullptr;
}

void NetPrefabSpawner::RefuseOnce(AssetId scene, std::string_view reason)
{
    if (!Refused.insert(scene).second)
        return;
    Logging.GetLogger<NetPrefabSpawner>().Error(
        "prefab {} will not spawn: {}. Entities the authority "
        "builds from it arrive with their state and no body.",
        AssetIdToString(scene), reason);
}

NetPrefabReadiness NetPrefabSpawner::Prepare(AssetId scene)
{
    if (!scene.IsValid())
        return NetPrefabReadiness::Unavailable;
    const std::string refusal = MakeResident(scene);
    if (refusal.empty())
        return NetPrefabReadiness::Ready;
    RefuseOnce(scene, refusal);
    return NetPrefabReadiness::Unavailable;
}

std::string NetPrefabSpawner::MakeResident(AssetId scene)
{
    if (Resident.contains(scene))
        return {};
    if (Assets == nullptr || Scenes == nullptr || SceneContext == nullptr)
        return "this process has no asset system";

    // Id first, exactly as an authored reference resolves: the id is what the
    // wire carries and the path is only how this machine finds the file. With
    // no fallback path, an id this build does not know resolves to nothing.
    const std::string path(
        Assets->ResolveRefPath(scene, std::string_view{}, AssetType::Scene));
    if (path.empty())
        return "no scene asset in this build has that id";

    // Held while this process has its content: a prefab resolved once is resolved for every peer
    // that spawns one afterwards, which is what keeps a join from paying a
    // file read inside a snapshot.
    AssetLease lease = Assets->LoadLease(path, AssetType::Scene);
    if (!lease.IsValid())
        return "'" + path + "' did not load";

    const SmapContents* contents = Scenes->Get(SceneHandle::FromToken(lease.OpaqueToken()));
    const std::size_t roots = contents != nullptr ? CountRootRecords(*contents) : 0;
    if (roots != 1)
        return "'" + path + "' expands to " + std::to_string(roots)
             + " root entities; a replicated spawn needs exactly one";

    Resident.emplace(scene, ResidentPrefab{ .Path = path,
                                            .Scene = std::move(lease),
                                            .Named = LoadSceneDependencies(*Assets, contents->Dependencies),
                                            .ReadFrom = {},
                                            .Root = {} });
    return {};
}

EntityId NetPrefabSpawner::Instantiate(AssetId scene,
                                       World& world,
                                       StoragePartitionId partition)
{
    const auto found = Resident.find(scene);
    if (found == Resident.end() || Assets == nullptr || Scenes == nullptr
        || SceneContext == nullptr)
        return EntityId{};

    const AssetRecord* record = Assets->Resolve(found->second.Path, AssetType::Scene);
    if (record == nullptr)
        return EntityId{};

    // Built per spawn: the scene is shared, the group identity is not, and it
    // is the group identity that makes one pawn's children distinguishable from
    // another's. The scene is already resident, so this is a decode of parsed
    // data rather than a file read.
    ScenePackageBuild build(*Assets, *Scenes, *record);
    build.Build(Serializers, SmapPackageOptions{ .StripAuthoredIdentity = true });
    if (!build.Settle())
    {
        RefuseOnce(scene, build.Error());
        return EntityId{};
    }

    const SceneInstanceId instance = MintRuntimeSceneInstanceId();
    std::unique_ptr<EntityBuildPackage> package = build.TakePackage();
    if (package == nullptr)
    {
        build.ReleaseScene();
        return EntityId{};
    }
    if (!StampSpawnGroup(*package, SceneInstance{ scene, instance }))
    {
        build.ReleaseScene();
        RefuseOnce(scene, "an entity already carries a group identity");
        return EntityId{};
    }

    std::vector<EntityId> created;
    ZoneImportError importError;
    const bool imported = ImportPackageIntoPartition(
        world, Schema, *package, partition, ZoneStateScope{}, Serializers, *SceneContext,
        &importError, &created);
    build.ReleaseScene();

    if (!imported)
    {
        // The import destroyed whatever it made, so there is nothing here but
        // the report.
        Logging.GetLogger<NetPrefabSpawner>().Error(
            "prefab '{}' failed to import: {}",
            found->second.Path, importError.Message);
        return EntityId{};
    }

    if (const EntityId root = SingleRoot(world, created); root.IsValid())
        return root;
    if (created.empty() && !IsSimulationAuthority(world))
        return world.CreateEntity(partition);

    // Validated at Prepare, so reaching here means the package disagreed with
    // the contents it was built from.
    Logging.GetLogger<NetPrefabSpawner>().Error(
        "prefab '{}' imported with no root entity",
        found->second.Path);
    for (const EntityId entity : created)
        if (world.IsAlive(entity))
            world.DestroyEntity(entity);
    return EntityId{};
}

const JsonValue* NetPrefabSpawner::RootComponent(AssetId scene, ComponentTypeId component)
{
    if (Prepare(scene) != NetPrefabReadiness::Ready)
        return nullptr;
    ResidentPrefab& prefab = Resident.at(scene);
    if (std::shared_ptr<const SmapContents> contents =
            Scenes->GetShared(SceneHandle::FromToken(prefab.Scene.OpaqueToken()));
        contents != prefab.ReadFrom)
    {
        prefab.ReadFrom = std::move(contents);
        prefab.Root.reset();
        if (const std::optional<EntityBuildPackage> package = SpawnSourcePackage(*Assets, *Scenes, Serializers, scene))
            if (const auto root = std::ranges::find(package->Entities(), false, &PackageEntity::HasParent);
                root != package->Entities().end())
                prefab.Root = *root;
    }
    const PackageComponent* const found = prefab.Root ? prefab.Root->Find(component) : nullptr;
    return found != nullptr && found->SerializedJson ? &*found->SerializedJson : nullptr;
}

void NetPrefabSpawner::Despawn(World& world, EntityId root)
{
    if (!root.IsValid() || !world.IsAlive(root))
        return;

    const SceneInstance* group = world.IsRegistered<SceneInstance>()
        ? world.TryGet<SceneInstance>(root)
        : nullptr;
    if (group == nullptr || world.TryGetResource<SceneInstanceIndex>() == nullptr)
    {
        world.DestroyEntity(root);
        return;
    }
    DestroySceneInstance(world, group->Id);
}
