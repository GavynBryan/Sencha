#pragma once

#include "CookStepCache.h"

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetPath.h>
#include <core/assets/ContentFolder.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>

// The active-publication paths one document cook reads and replaces, derived
// once from the source and the resolved document identity. The stem mirrors
// the source's directory under the cooked root (levels/room_2, prefabs/turret),
// so a document cooks beside its family wherever it was authored. A world cook
// publishes under a content-addressed stem inside its output namespace, so the
// stem folds the document hash; a standalone cook publishes under its bare stem.
struct DocumentCookPaths
{
    std::string           Target; // the stem without the hash: the same from one cook to the next
    std::string           Stem; // directory-qualified publication stem (no extension)
    std::filesystem::path CookedDir;
    std::filesystem::path Scene; // the .smap
    std::filesystem::path Receipt;
    std::filesystem::path Index;
};

// Where an asset lies on disk: authored content under the root, what a cook
// generated under its .cooked folder.
[[nodiscard]] inline std::filesystem::path CookAssetFilePath(const std::filesystem::path& assetsRoot,
                                                             std::string_view assetPath)
{
    const std::filesystem::path relative(ContentRelativePath(assetPath));
    std::filesystem::path physical = assetsRoot / relative;
    std::error_code ec;
    if (!std::filesystem::exists(physical, ec))
        physical = assetsRoot / kCookedCacheDirName / relative;
    return physical;
}

// `outputNamespace` is empty for a document cooked by itself, as `stem`.
[[nodiscard]] inline std::string DocumentCookTarget(std::string_view sourceRel, std::string_view stem,
                                                    std::string_view outputNamespace = {})
{
    return (std::filesystem::path(sourceRel).parent_path() / (outputNamespace.empty() ? stem : outputNamespace))
        .generic_string();
}

[[nodiscard]] inline DocumentCookPaths DeriveDocumentCookPaths(
    const std::filesystem::path& assetsRoot, std::string_view sourceRel,
    std::string_view stem, const std::string& outputNamespace,
    std::uint64_t documentHash)
{
    DocumentCookPaths paths;
    paths.Target = DocumentCookTarget(sourceRel, stem, outputNamespace);
    paths.Stem = outputNamespace.empty() ? paths.Target : std::format("{}/{:016x}", paths.Target, documentHash);
    paths.CookedDir = assetsRoot / kCookedCacheDirName;
    paths.Scene = paths.CookedDir / (paths.Stem + ".smap");
    paths.Receipt = DocumentCookReceiptPath(assetsRoot, sourceRel, paths.Target);
    paths.Index = paths.CookedDir / kCookedCacheIndexFileName;
    return paths;
}
