#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

//=============================================================================
// MaterialLibrary: the editor's list of pickable materials. (04-§3)
//
// Every material in the project's content roots. A folder's are listed as the cook
// lists its files, so the editor and a game agree on every asset:// path.
//=============================================================================

struct MaterialAsset
{
    std::string Path;        // virtual path, e.g. asset://materials/dev/gray.smat
    std::string DisplayName; // friendly label, e.g. materials/dev/gray
};

// The friendly label for a material's virtual path: the one rule every panel
// shares with Rescan, so an AssetRef held outside the library (active material,
// clipboard) displays identically to a scanned entry.
// "asset://materials/dev/gray.smat" -> "materials/dev/gray"
[[nodiscard]] std::string MaterialDisplayName(std::string_view virtualPath);
// The last part of it: "asset://materials/dev/gray.smat" -> "gray".
[[nodiscard]] std::string MaterialLeafName(std::string_view virtualPath);

class MaterialLibrary
{
public:
    // Rebuilds the list from a fresh read of the given roots (the project's
    // content roots; the union matches what the asset system mounts). Missing
    // or empty roots contribute nothing.
    void Rescan(std::span<const std::string> roots);
    void Clear();

    [[nodiscard]] const std::vector<MaterialAsset>& Materials() const { return Entries; }
    [[nodiscard]] std::span<const std::string> Roots() const { return ScannedRoots; }

private:
    std::vector<MaterialAsset> Entries;
    std::vector<std::string> ScannedRoots;
};
