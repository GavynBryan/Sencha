#pragma once

#include "project/ReferenceIndex.h"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Which of a project's scenes a running game can ask for besides the level it
// was launched in, and which of those are prefabs. A scene does not say it is a
// prefab: docs/editor/level-design.md, "Play".
class LoadableScenes
{
public:
    // Reads the content documents under `contentRoots` that changed since the
    // last refresh. Scenes outside `assetsRoot` are left out: nothing cooks them.
    void Refresh(const std::filesystem::path& assetsRoot, std::span<const std::filesystem::path> contentRoots);

    // As asset paths, sorted.
    [[nodiscard]] std::span<const std::string> Paths() const { return Scenes; }
    [[nodiscard]] bool IsPrefab(std::string_view assetPath) const;

private:
    ProjectFileIndex Files;
    ReferenceIndex References;
    std::vector<std::string> Scenes;
};

// Whether a scene is kept where levels are, which makes it a level whatever
// names it.
[[nodiscard]] bool LiesAmongLevels(std::string_view assetPath);
