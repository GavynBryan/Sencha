#pragma once

#include <core/assets/AssetPath.h>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

// The two path conversions everything around scene sources performs: an
// asset:// reference to the file it names under the content roots, and the
// stem a source is called by where it appears as one thing (a browser cell, a
// nameless placement's row). One definition, because three call sites already
// grew their own.

[[nodiscard]] inline std::filesystem::path ResolveSceneSourceFile(
    std::span<const std::filesystem::path> roots, std::string_view assetPath)
{
    if (!assetPath.starts_with(kAssetPathPrefix))
        return {};
    const std::string_view relative = ContentRelativePath(assetPath);
    for (const std::filesystem::path& root : roots)
    {
        std::error_code ec;
        if (std::filesystem::path candidate = root / relative;
            std::filesystem::is_regular_file(candidate, ec))
        {
            return candidate;
        }
    }
    return {};
}

// `file` named from `root`; empty when it is not under it.
[[nodiscard]] inline std::string PathUnderRoot(const std::filesystem::path& file, const std::filesystem::path& root)
{
    const std::filesystem::path relative = file.lexically_relative(root);
    return relative.empty() || *relative.begin() == ".." ? std::string() : relative.generic_string();
}

// The inverse of ResolveSceneSourceFile: the asset:// path a file is known
// by, or empty when it lives under none of the roots (an unsaved document, a
// file outside the project). The file need not exist yet. One reached through a
// link inside a root goes by where the link is, as a scan of the root names it.
[[nodiscard]] inline std::string MakeSceneSourcePath(
    std::span<const std::filesystem::path> roots, const std::filesystem::path& file)
{
    const auto spelled = [](const std::filesystem::path& path) {
        std::error_code ec;
        return std::filesystem::absolute(path, ec).lexically_normal();
    };
    const auto resolved = [](const std::filesystem::path& path) {
        std::error_code ec;
        return std::filesystem::weakly_canonical(path, ec);
    };
    for (const std::filesystem::path& root : roots)
        if (const std::string relative = PathUnderRoot(spelled(file), spelled(root)); !relative.empty())
            return AssetPathOf(relative);
    for (const std::filesystem::path& root : roots)
        if (const std::string relative = PathUnderRoot(resolved(file), resolved(root)); !relative.empty())
            return AssetPathOf(relative);
    return {};
}

[[nodiscard]] inline std::string_view SceneSourceStem(std::string_view assetPath)
{
    const std::size_t slash = assetPath.find_last_of('/');
    std::string_view leaf =
        slash == std::string_view::npos ? assetPath : assetPath.substr(slash + 1);
    if (leaf.ends_with(".sscene"))
        leaf.remove_suffix(sizeof(".sscene") - 1);
    return leaf;
}
