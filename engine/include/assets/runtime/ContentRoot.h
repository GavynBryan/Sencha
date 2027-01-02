#pragma once

#include <assets/package/PackageFormat.h>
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
    std::shared_ptr<const IAssetContent> Content;
};

struct ContentRootAssets
{
    // Those whose bytes the root has.
    std::vector<ContentRootAsset> Held;
    // Known to a package of one group, and in the packages of the others.
    std::vector<PackageGroupListing> OtherGroups;
    // Which build of the game a package says it was made for. A folder says none.
    std::string Build;
};

// Nothing, with why in `error`, when the root cannot be read.
[[nodiscard]] ContentRootAssets ReadContentRoot(const std::filesystem::path& root, std::string& error);

[[nodiscard]] bool IsPackageFile(const std::filesystem::path& root);

// Whether there is a package, or a folder, where the root says. Does not open it.
[[nodiscard]] bool ContentRootExists(const std::filesystem::path& root);
