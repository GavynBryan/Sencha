#include "PublishedCook.h"

#include "DocumentCookPaths.h"
#include "EditorDocument.h"

#include <core/assets/AssetPath.h>
#include <core/json/JsonParser.h>
#include <zone/WorldPartitionManifest.h>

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
