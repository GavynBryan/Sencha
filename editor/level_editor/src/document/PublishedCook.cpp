#include "PublishedCook.h"

#include "DocumentCook.h"
#include "DocumentCookPaths.h"
#include "EditorDocument.h"

#include <assets/cook/CookedCache.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRegistry.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <world/scene/SmapFormat.h>
#include <zone/WorldPartitionManifest.h>

#include <cstddef>
#include <vector>

std::string StandaloneCookName(const EditorDocument& document)
{
    return document.HasFilePath()
        ? std::filesystem::path(document.GetDisplayName()).stem().string()
        : "untitled";
}

std::string StandaloneCookSource(const EditorDocument& document, std::string_view levelName)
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
    return DeriveDocumentCookPaths(assetsRoot, StandaloneCookSource(document, levelName), levelName, {}, 0).Scene;
}

std::filesystem::path WorldCookScenePath(const std::filesystem::path& assetsRoot, std::string_view worldStem,
                                         std::optional<ZoneId> zone)
{
    const std::optional<JsonValue> json =
        JsonParseFile(assetsRoot / ".cooked/worlds" / (std::string(worldStem) + ".sworld.json"));
    const std::optional<WorldPartitionManifest> manifest =
        json ? ReadWorldPartitionManifest(*json, nullptr) : std::nullopt;
    if (!manifest)
        return {};
    std::string sceneRef = manifest->CookedWorldSceneRef;
    if (zone)
    {
        const ZoneHeader* header = FindZoneHeader(*manifest, *zone);
        sceneRef = header != nullptr ? header->CookedSceneRef : std::string();
    }
    return sceneRef.empty() ? std::filesystem::path() : assetsRoot / sceneRef;
}

void MountCookedScene(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& scene)
{
    const auto mountIfCooked = [&](const std::string& assetPath)
    {
        const std::filesystem::path file = root.Cooked / ContentRelativePath(assetPath);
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
