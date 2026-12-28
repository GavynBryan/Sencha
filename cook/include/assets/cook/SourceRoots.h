#pragma once

#include <filesystem>
#include <string_view>

// The files the engine's own content is cooked from.
[[nodiscard]] std::filesystem::path EngineContentSources();

// Where an authored file a cook names is: under the content root being cooked, else in
// the content the engine ships, the order the runtime mounts them in. Cook-only.
class SourceRoots
{
public:
    explicit SourceRoots(const std::filesystem::path& assetsRoot);

    // Empty when neither holds it, or the path climbs out of the root.
    [[nodiscard]] std::filesystem::path Find(std::string_view relPath) const;

private:
    std::filesystem::path Own;
    std::filesystem::path Engine;
};
