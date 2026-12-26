#include "PublishedCook.h"

#include "DocumentCook.h"
#include "DocumentCookPaths.h"
#include "document/EditorDocument.h"

#include <assets/cook/AssetFiles.h>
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
#include <utility>
#include <vector>

namespace
{
std::filesystem::path CookedFile(const ContentRootPaths& root, std::string_view assetPath)
{
    return root.Cooked / ContentRelativePath(assetPath);
}

// Absent when no cook published it, and, once logged, when its file cannot be read.
std::optional<WorldPartitionManifest> ReadPublishedWorld(const std::filesystem::path& assetsRoot,
                                                         std::string_view worldStem, Logger& log)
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
    log.Error("'{}': {}", file.generic_string(), wrong);
    return std::nullopt;
}

// Its world scene, if it has one, and then its zones'.
std::vector<std::string> ScenesLoadedBy(const WorldPartitionManifest& world)
{
    std::vector<std::string> scenes;
    if (world.CookedWorldSceneRef.IsValid())
        scenes.push_back(world.CookedWorldSceneRef.Path);
    for (const ZoneHeader& zone : world.Zones)
        if (zone.CookedSceneRef.IsValid())
            scenes.push_back(zone.CookedSceneRef.Path);
    return scenes;
}

// Every asset a published scene names, cooked with it or authored. Absent when its file cannot be read.
std::optional<std::vector<std::string>> AssetsNamedBy(const std::filesystem::path& scene)
{
    std::vector<std::byte> bytes;
    SmapContents named;
    if (!ReadFileBytes(scene, bytes) || !ReadSmapMetadata(bytes, named))
        return std::nullopt;
    std::vector<std::string> assets;
    for (const SmapDependency& dependency : named.Dependencies)
        assets.push_back(dependency.Path);
    if (named.Sidecars.Collision)
        assets.push_back(named.Sidecars.Collision->Shape.Path);
    for (const std::optional<AssetRef>& sidecar :
         { named.Sidecars.Probes, named.Sidecars.Navigation, named.Sidecars.Acoustics })
        if (sidecar)
            assets.push_back(sidecar->Path);
    return assets;
}

// The id the index gives a published file, which it will go by once the root is mounted again.
void AssignRecordedId(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& file)
{
    CookedCacheIndex index;
    if (!CookedCacheIndex::LoadFromFile((root.Cooked / kCookedCacheIndexFileName).generic_string(), index))
        return;
    const std::string path = AssetPathOf(file.lexically_relative(root.Cooked).generic_string());
    for (const auto& [key, entry] : index.Entries())
        for (const CookedArtifact& artifact : entry.Artifacts)
            if (artifact.Path == path)
                (void)assets.Registry.AssignIdFromMount(path, artifact.Id, assets.Registry.MountHolding(root.Authored));
}

// A file a cook wrote, as the stack reads it from now on: registered by its
// location when it is new, and replaced in place where the stack holds it already.
void MountCookedFile(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& file)
{
    std::error_code ec;
    const std::filesystem::path relative = std::filesystem::relative(file, root.Cooked, ec);
    if (ec || relative.empty())
        return; // the cache went away under the cook: nothing to resolve
    const std::string path = AssetPathOf(relative.generic_string());
    (void)RegisterAssetFile(path, file, assets.Registry, assets.Assets.Kinds());
    const AssetRecord* record = assets.Registry.FindByPath(path);
    if (record == nullptr || record->Mount != assets.Registry.MountHolding(root.Authored)
        || !assets.Assets.IsResident(path, record->Type))
        return; // nothing holds what this file says
    if (IAssetStager* stager = assets.Assets.LoaderFor(record->Type); stager != nullptr)
        (void)assets.Assets.Reload(stager->LoadStaged(*record, *assets.Assets.CatalogSnapshot()));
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
    const std::optional<WorldPartitionManifest> world = ReadPublishedWorld(
        assetsRoot, worldStem, logging.GetLogger<WorldPartitionManifest>());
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

std::optional<std::set<std::filesystem::path>> FilesAPublishedWorldLoads(const std::filesystem::path& assetsRoot,
                                                                         std::string_view worldStem, Logger& log)
{
    std::set<std::filesystem::path> loaded;
    std::error_code ec;
    const bool published = std::filesystem::exists(CookedWorldPath(assetsRoot, worldStem), ec);
    if (!published && !ec)
        return loaded;
    const std::optional<WorldPartitionManifest> world = ReadPublishedWorld(assetsRoot, worldStem, log);
    if (!world)
        return std::nullopt;
    const ContentRootPaths root = ResolveContentRoot(assetsRoot);
    for (const std::string& scene : ScenesLoadedBy(*world))
    {
        std::optional<std::vector<std::string>> assets = AssetsNamedBy(CookedFile(root, scene));
        if (!assets)
            return std::nullopt;
        assets->push_back(scene);
        for (const std::string& asset : *assets)
        {
            loaded.insert(std::filesystem::weakly_canonical(CookedFile(root, asset), ec));
            if (ec)
                return std::nullopt;
        }
    }
    return loaded;
}

void MountCookedScene(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& scene)
{
    for (const std::string& asset : AssetsNamedBy(scene).value_or(std::vector<std::string>{}))
    {
        const std::filesystem::path file = CookedFile(root, asset);
        std::error_code ec;
        if (std::filesystem::is_regular_file(file, ec))
            MountCookedFile(root, assets, file);
    }
    MountCookedFile(root, assets, scene);
}

void MountCookedWorld(const std::filesystem::path& assetsRoot, RuntimeAssets& assets, std::string_view worldStem,
                      LoggingProvider& logging)
{
    const std::optional<WorldPartitionManifest> world = ReadPublishedWorld(
        assetsRoot, worldStem, logging.GetLogger<WorldPartitionManifest>());
    if (!world)
        return;
    const ContentRootPaths root = ResolveContentRoot(assetsRoot);
    for (const std::string& scene : ScenesLoadedBy(*world))
        MountCookedScene(root, assets, CookedFile(root, scene));
    MountCookedFile(root, assets, CookedWorldPath(assetsRoot, worldStem));
    AssignRecordedId(root, assets, CookedWorldPath(assetsRoot, worldStem));
}

void MountStandaloneCook(const ContentRootPaths& root, RuntimeAssets& assets, const DocumentCookResult& cook)
{
    const ContentMountId mount = assets.Registry.MountHolding(root.Authored);
    for (const std::string& path : cook.WithdrawnPaths)
        (void)assets.Registry.Unregister(path, mount);
    MountCookedScene(root, assets, cook.CookedScenePath);
    AssignRecordedId(root, assets, cook.CookedScenePath);
}
