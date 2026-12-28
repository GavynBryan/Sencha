#include <core/assets/AssetStager.h>

#include <core/assets/AssetContent.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

namespace
{
// One only: an asset that is also declared as required stays so.
bool RemoveOne(std::vector<AssetRef>& references, const AssetRef& reference)
{
    const auto found = std::ranges::find(references, reference);
    if (found == references.end())
        return false;
    references.erase(found);
    return true;
}
}

bool AssetStaging::ReadBytes(std::vector<std::byte>& out)
{
    std::string why;
    if (ReadAssetBytes(Record, out, why))
        return true;
    Error = std::format("'{}' could not be read: {}", Record.Path, why);
    return false;
}

bool AssetStaging::GoWithout(const AssetRef& declared, std::vector<std::string> mendedBy)
{
    // `declared` may be an element of the lists.
    const AssetRef reference = declared;
    if (!RemoveOne(OptionalDependencies, reference))
        return false;
    (void)RemoveOne(Dependencies, reference);
    std::ranges::move(mendedBy, std::back_inserter(Sources));
    return true;
}
