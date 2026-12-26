#pragma once

#include <authored/AuthoredParameters.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class DataDocumentStore;

// The parameters each data asset declares, as its open document or its file has them now.
// Read once for each version of the store, since a sheet asks every frame.
class DeclaredParameters
{
public:
    explicit DeclaredParameters(const DataDocumentStore& store) : Store(store) {}

    // Null when the asset cannot be read. Holds until the store changes.
    [[nodiscard]] const std::vector<AuthoredParameter>* Of(std::string_view virtualPath) const;

private:
    [[nodiscard]] std::optional<std::vector<AuthoredParameter>> Read(std::string_view virtualPath) const;

    const DataDocumentStore& Store;
    mutable std::uint64_t ReadAt = 0;
    mutable std::map<std::string, std::optional<std::vector<AuthoredParameter>>, std::less<>> ByAsset;
};
