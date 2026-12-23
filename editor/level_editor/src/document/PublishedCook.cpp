#include "PublishedCook.h"

#include "DocumentCook.h"
#include "DocumentCookPaths.h"
#include "EditorDocument.h"

#include <assets/cook/CookedCache.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRegistry.h>
#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <world/LevelReference.h>
#include <world/scene/SmapFormat.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>

#include <cstddef>
#include <vector>

namespace
{
std::filesystem::path CookedFile(const ContentRootPaths& root, std::string_view assetPath)
{
    return root.Cooked / ContentRelativePath(assetPath);
}

// Absent when no cook published it, and, once logged, when its file cannot be read.
std::optional<WorldPartitionManifest> ReadPublishedWorld(const std::filesystem::path& assetsRoot,
                                                         std::string_view worldStem, LoggingProvider& logging)
{
    const std::filesystem::path file = CookedWorldPath(assetsRoot, worldStem);
    std::error_code ec;
    if (!std::filesystem::exists(file, ec))
        return std::nullopt;
    std::vector<std::byte> bytes;
    WorldPartitionManifest world;
    std::string wrong = "it cannot be read";
    if (ReadFileBytes(file, bytes) && DecodeCookedWorld(bytes, world, &wrong))
        return world;
    logging.GetLogger<WorldPartitionManifest>().Error("'{}': {}", file.generic_string(), wrong);
    return std::nullopt;
}
} // namespace

std::string StandaloneCookName(const EditorDocument& document)
{
    return document.HasFilePath()
        ? std::filesystem::path(document.GetDisplayName()).stem().string()
        : "untitled";
}

std::string DocumentCookSource(const EditorDocument& document, std::string_view levelName)
{
    if (const std::string assetPath = document.SourceAssetPath(); assetPath.starts_with(kAssetPathPrefix))
        return assetPath.substr(kAssetPathPrefix.size());
    return "levels/" + std::string(levelName) + ".sscene";
}

std::filesystem::path StandaloneCookScenePath(const std::filesystem::path& assetsRoot,
                                              const EditorDocument& document)
{
    if (!document.HasFilePath())
        return {};
    const std::string levelName = StandaloneCookName(document);
    return DeriveDocumentCookPaths(assetsRoot, DocumentCookSource(document, levelName), levelName, {}, 0).Scene;
}

std::filesystem::path CookedWorldPath(const std::filesystem::path& assetsRoot, std::string_view worldStem)
{
    return CookedFile(ResolveContentRoot(assetsRoot),
                      CookedAssetOf({ .Kind = LevelKind::World, .Name = std::string(worldStem) }).Path);
}

std::filesystem::path WorldCookScenePath(const std::filesystem::path& assetsRoot, std::string_view worldStem,
                                         std::optional<ZoneId> zone, LoggingProvider& logging)
{
    const std::optional<WorldPartitionManifest> world = ReadPublishedWorld(assetsRoot, worldStem, logging);
    if (!world)
        return {};
    AssetRef scene = world->CookedWorldSceneRef;
    if (zone)
    {
        const ZoneHeader* header = FindZoneHeader(*world, *zone);
        scene = header != nullptr ? header->CookedSceneRef : AssetRef{};
    }
    return scene.IsValid() ? CookedFile(ResolveContentRoot(assetsRoot), scene.Path) : std::filesystem::path();
}

void MountCookedScene(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& scene)
{
    const auto mountIfCooked = [&](const std::string& assetPath)
    {
        const std::filesystem::path file = CookedFile(root, assetPath);
        std::error_code ec;
        if (std::filesystem::is_regular_file(file, ec))
            MountCookedFile(root, assets, file);
    };

    std::vector<std::byte> bytes;
    SmapContents named;
    if (ReadFileBytes(scene, bytes) && ReadSmapMetadata(bytes, named))
    {
        for (const SmapDependency& dependency : named.Dependencies)
            mountIfCooked(dependency.Path);
        if (named.Sidecars.Collision)
            mountIfCooked(named.Sidecars.Collision->Shape.Path);
        if (named.Sidecars.Probes)
            mountIfCooked(named.Sidecars.Probes->Path);
        if (named.Sidecars.Navigation)
            mountIfCooked(named.Sidecars.Navigation->Path);
        if (named.Sidecars.Acoustics)
            mountIfCooked(named.Sidecars.Acoustics->Path);
    }
    MountCookedFile(root, assets, scene);
}

void MountCookedWorld(const std::filesystem::path& assetsRoot, RuntimeAssets& assets, std::string_view worldStem,
                      LoggingProvider& logging)
{
    const std::optional<WorldPartitionManifest> world = ReadPublishedWorld(assetsRoot, worldStem, logging);
    if (!world)
        return;
    const ContentRootPaths root = ResolveContentRoot(assetsRoot);
    if (world->CookedWorldSceneRef.IsValid())
        MountCookedScene(root, assets, CookedFile(root, world->CookedWorldSceneRef.Path));
    for (const ZoneHeader& zone : world->Zones)
        if (zone.CookedSceneRef.IsValid())
            MountCookedScene(root, assets, CookedFile(root, zone.CookedSceneRef.Path));
    MountCookedFile(root, assets, CookedWorldPath(assetsRoot, worldStem));
}

void MountStandaloneCook(const ContentRootPaths& root, RuntimeAssets& assets, const DocumentCookResult& cook)
{
    const ContentMountId mount = assets.Registry.MountHolding(root.Authored);
    for (const std::string& path : cook.WithdrawnPaths)
        (void)assets.Registry.Unregister(path, mount);
    MountCookedScene(root, assets, cook.CookedScenePath);
    CookedCacheIndex index;
    if (!CookedCacheIndex::LoadFromFile((root.Cooked / kCookedCacheIndexFileName).generic_string(), index))
        return;
    const std::string path = AssetPathOf(cook.CookedScenePath.lexically_relative(root.Cooked).generic_string());
    for (const auto& [key, entry] : index.Entries())
        for (const CookedArtifact& artifact : entry.Artifacts)
            if (artifact.Path == path)
                (void)assets.Registry.AssignIdFromMount(path, artifact.Id, mount);
}
