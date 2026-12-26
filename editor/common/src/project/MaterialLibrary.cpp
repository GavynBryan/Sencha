#include "MaterialLibrary.h"

#include "text/PathLeaf.h"

#include <assets/runtime/ContentRoot.h>
#include <core/assets/AssetPath.h>
#include <core/assets/ContentFolder.h>

#include <algorithm>
#include <filesystem>
#include <utility>

std::string MaterialDisplayName(std::string_view virtualPath)
{
    std::string_view name = ContentRelativePath(virtualPath);
    constexpr std::string_view kExtension = ".smat";
    if (name.ends_with(kExtension))
        name.remove_suffix(kExtension.size());
    return std::string(name);
}

std::string MaterialLeafName(std::string_view virtualPath)
{
    return std::string(PathLeaf(MaterialDisplayName(virtualPath)));
}

void MaterialLibrary::Clear()
{
    Entries.clear();
    ScannedRoots.clear();
}

void MaterialLibrary::Rescan(std::span<const std::string> roots)
{
    // Copy first: callers may pass the previously scanned roots (Roots()),
    // which alias the vector this replaces.
    std::vector<std::string> scanned(roots.begin(), roots.end());
    Entries.clear();
    ScannedRoots = std::move(scanned);

    const auto list = [this](std::string path) {
        std::string name = MaterialDisplayName(path);
        Entries.push_back(MaterialAsset{ std::move(path), std::move(name) });
    };
    for (const std::string& root : ScannedRoots)
    {
        if (root.empty())
            continue;
        if (IsPackageFile(root))
        {
            std::string unmounted; // reported when it was mounted
            const ContentRootAssets assets = ReadContentRoot(root, unmounted);
            for (const ContentRootAsset& asset : assets.Held)
                if (asset.Entry.Type == AssetType::Material)
                    list(asset.Entry.Path);
            continue;
        }
        (void)VisitContentFiles(root, [&](const std::filesystem::path& file) {
            if (file.extension() == ".smat")
                list(AssetPathOf(file.lexically_relative(root).generic_string()));
        });
    }

    std::sort(Entries.begin(), Entries.end(),
              [](const MaterialAsset& a, const MaterialAsset& b) { return a.Path < b.Path; });
    // Two roots carrying the same root-relative path resolve to one asset://
    // ref at load time; list it once.
    Entries.erase(std::unique(Entries.begin(), Entries.end(),
                              [](const MaterialAsset& a, const MaterialAsset& b) {
                                  return a.Path == b.Path;
                              }),
                  Entries.end());
}
