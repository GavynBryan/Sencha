#pragma once

#include <core/assets/AssetContent.h>
#include <core/assets/ContentManifest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// A content root is a folder of files with the cook's manifest in it, or a package made of
// one. Its path says which (docs/assets/architecture.md, "Content roots").

struct ContentRootAsset
{
    ContentManifestEntry Entry;
    // Null when the root only lists it.
    std::shared_ptr<const IAssetContent> Content;
    // The package group with its bytes, when the root only lists it.
    std::string HeldByGroup{};
};

// Every asset of the root, those it only lists last. Nothing, with why in `error`, when it
// cannot be read.
[[nodiscard]] std::vector<ContentRootAsset> ReadContentRoot(const std::filesystem::path& root, std::string& error);

[[nodiscard]] bool IsPackageFile(const std::filesystem::path& root);
