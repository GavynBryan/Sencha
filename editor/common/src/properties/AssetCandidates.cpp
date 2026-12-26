#include "properties/AssetCandidates.h"

#include <core/assets/AssetRegistry.h>

#include <algorithm>

std::vector<AssetCandidate> FindAssetCandidates(const AssetRegistry& catalog, AssetType type,
                                                std::string_view dataSubtype)
{
    const auto isWanted = [&](const DataAssetHeader& data) {
        return !data.Abstract && (dataSubtype.empty() || data.Subtype == dataSubtype);
    };
    std::vector<AssetCandidate> found;
    for (const auto& [path, record] : catalog.Records())
        if (record.Type == type && (type != AssetType::Data || isWanted(record.Data)))
            found.push_back({ path, record.Id });
    std::ranges::sort(found, {}, &AssetCandidate::Path);
    return found;
}
