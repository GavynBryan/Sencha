#pragma once

#include <assets/cook/AssetFiles.h>
#include <core/assets/AssetPath.h>
#include <core/assets/ContentFolder.h>

#include <filesystem>
#include <string_view>

// Registers every file under `rootDirectory` that a kind in `kinds` claims, for a test that writes
// content and cooks none of it. False when a file was refused or the folder cannot be listed.
inline bool ScanAssetsDirectory(std::string_view rootDirectory, AssetRegistry& registry, const AssetKindRegistry& kinds)
{
    const std::filesystem::path root(rootDirectory);
    bool ok = true;
    const std::error_code stopped = VisitContentFiles(root, [&](const std::filesystem::path& file) {
        const std::string path = AssetPathOf(file.lexically_relative(root).generic_string());
        if (DescribeAssetFile(path, file, kinds).has_value())
            ok = RegisterAssetFile(path, file, registry, kinds) && ok;
    });
    return ok && !stopped;
}
