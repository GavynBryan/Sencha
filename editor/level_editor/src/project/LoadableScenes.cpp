#include "LoadableScenes.h"

#include "project/ProjectFiles.h"
#include "project/ReferenceIndex.h"

#include <core/assets/AssetPath.h>

#include <algorithm>

bool LiesAmongLevels(std::string_view assetPath)
{
    return ContentRelativePath(assetPath).starts_with("levels/");
}

void LoadableScenes::Refresh(const std::filesystem::path& assetsRoot,
                             std::span<const std::filesystem::path> contentRoots)
{
    (void)Files.Refresh(contentRoots);
    const std::span<const ProjectFile> files = Files.Files();
    References.Refresh(files, {}, ReadProjectFileText);

    Scenes.clear();
    for (const ProjectFile& file : files)
    {
        const std::string_view relative = ContentRelativePath(file.AssetPath);
        std::error_code ec;
        if (file.Extension == ".sscene"
            && (relative.starts_with("prefabs/") || !References.IsUnused(file.AssetPath))
            && std::filesystem::is_regular_file(assetsRoot / relative, ec))
            Scenes.push_back(file.AssetPath);
    }
}

bool LoadableScenes::IsPrefab(std::string_view assetPath) const
{
    return !LiesAmongLevels(assetPath)
        && std::ranges::binary_search(Scenes, AssetPathOf(ContentRelativePath(assetPath)));
}
