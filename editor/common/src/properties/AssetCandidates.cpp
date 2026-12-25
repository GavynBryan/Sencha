#include "properties/AssetCandidates.h"

#include <core/assets/AssetRegistry.h>

#include <algorithm>

std::vector<AssetCandidate> FindAssetCandidates(const AssetRegistry& catalog, AssetType type,
                                                std::string_view dataSubtype)
{
    const bool narrowed = type == AssetType::Data && !dataSubtype.empty();
    std::vector<AssetCandidate> found;
    for (const auto& [path, record] : catalog.Records())
        if (record.Type == type && (!narrowed || (record.Data.Subtype == dataSubtype && !record.Data.Abstract)))
            found.push_back({ path, record.Id });
    std::ranges::sort(found, {}, &AssetCandidate::Path);
    return found;
}
