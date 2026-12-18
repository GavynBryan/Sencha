#include "LoadableScenes.h"

#include "project/ProjectFiles.h"
#include "project/ReferenceIndex.h"

#include <core/assets/AssetPath.h>
#include <core/containers/DependencyOrder.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace
{
    bool IsScene(std::string_view assetPath)
    {
        return assetPath.ends_with(".sscene");
    }
}

bool LiesAmongLevels(std::string_view assetPath)
{
    return ContentRelativePath(assetPath).starts_with("levels/");
}

bool LoadableScenes::Refresh(const std::filesystem::path& assetsRoot,
                             std::span<const std::filesystem::path> contentRoots)
{
    if (!Files.Refresh(contentRoots))
        return false;
    const std::span<const ProjectFile> files = Files.Files();
    References.Refresh(files, {}, ReadProjectFileText);

    Scenes.clear();
    for (const ProjectFile& file : files)
    {
        const std::string_view relative = ContentRelativePath(file.AssetPath);
        std::error_code ec;
        if (IsScene(file.AssetPath) && (relative.starts_with("prefabs/") || IsNamed(file.AssetPath))
            && std::filesystem::is_regular_file(assetsRoot / relative, ec))
            Scenes.push_back(file.AssetPath);
    }
    Order();
    return true;
}

std::vector<std::string> LoadableScenes::ScenesNamedBy(std::string_view scene) const
{
    std::vector<std::string> named;
    std::unordered_set<std::string_view> seen{ scene };
    std::vector<std::string_view> unread{ scene };
    while (!unread.empty())
    {
        const std::string_view document = unread.back();
        unread.pop_back();
        for (const std::string& used : References.Uses(document))
        {
            if (!seen.insert(used).second)
                continue;
            if (IsScene(used))
                named.push_back(used);
            else
                unread.push_back(used);
        }
    }
    return named;
}

void LoadableScenes::Order()
{
    std::unordered_map<std::string_view, std::size_t> indexOf;
    for (std::size_t i = 0; i < Scenes.size(); ++i)
        indexOf.emplace(Scenes[i], i);
    std::vector<std::vector<std::size_t>> dependencies(Scenes.size());
    for (std::size_t i = 0; i < Scenes.size(); ++i)
        for (const std::string& named : ScenesNamedBy(Scenes[i]))
            if (const auto found = indexOf.find(named); found != indexOf.end())
                dependencies[i].push_back(found->second);

    // A scene in a cycle still cooks, after the rest, in path order.
    const DependencyOrder order = OrderByDependencies(dependencies);
    std::vector<std::string> ordered;
    ordered.reserve(Scenes.size());
    for (const std::span<const std::size_t> part : { std::span(order.Order), std::span(order.Unordered) })
        for (const std::size_t i : part)
            ordered.push_back(Scenes[i]);
    Scenes = std::move(ordered);
}

bool LoadableScenes::IsPrefab(std::string_view assetPath) const
{
    return !LiesAmongLevels(assetPath)
        && std::ranges::find(Scenes, AssetPathOf(ContentRelativePath(assetPath))) != Scenes.end();
}

bool LoadableScenes::IsNamed(std::string_view assetPath) const
{
    return !References.IsUnused(assetPath);
}
