#pragma once

#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>

#include <string>
#include <string_view>
#include <vector>

class AssetRegistry;

struct AssetCandidate
{
    std::string Path;
    AssetId Id;
};

// What can be picked where an asset of `type` goes, by path, for every picker alike. A data asset is of
// `dataSubtype` where one is named, and never abstract. It reads the whole registry: ask as a picker opens.
[[nodiscard]] std::vector<AssetCandidate> FindAssetCandidates(const AssetRegistry& catalog, AssetType type,
                                                              std::string_view dataSubtype);
