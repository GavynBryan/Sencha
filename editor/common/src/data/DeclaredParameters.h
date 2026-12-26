#pragma once

#include <authored/AuthoredParameters.h>
#include <core/json/JsonValue.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

class DataDocumentStore;
struct DataFieldSchema;

// The parameters each data asset declares, as its open document or its file has them now.
// Read once for each version of the store, since a sheet asks every frame.
class DeclaredParameters
{
public:
    explicit DeclaredParameters(const DataDocumentStore& store) : Store(store) {}

    struct Reading
    {
        std::vector<AuthoredParameter> Parameters;
        // Why there are none, for an asset whose declaration cannot be read.
        std::string Error;
    };

    // The asset whose parameters `list` gives, by the reference `record` holds and where that
    // asset is now; empty when it names none.
    [[nodiscard]] std::string AssetNamedBy(const JsonValue& record, const DataFieldSchema& list) const;

    // Null when there is no such asset. Holds until the store changes.
    [[nodiscard]] const Reading* Of(std::string_view virtualPath) const;

private:
    [[nodiscard]] Reading Read(std::string_view virtualPath) const;

    const DataDocumentStore& Store;
    mutable std::uint64_t ReadAt = 0;
    mutable std::map<std::string, Reading, std::less<>> ByAsset;
};
