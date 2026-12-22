#pragma once

#include <assets/data/DataDefinitionStaging.h>
#include <core/assets/AssetRecord.h>
#include <core/json/JsonValue.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

// A source read and parsed, or why it was not. Owns the root a DataSourceRead points to.
struct DataSourceRoot
{
    std::optional<JsonValue> Root;
    std::string Problem;
};

// `record`, or null for a path that names nothing, as a definition to compose from.
[[nodiscard]] DataSourceRoot ReadDataSource(const AssetRecord* record);

using DataRootProvider = std::function<DataSourceRoot(std::string_view path)>;

// Holds every source it read until it ends: composition points into them.
class DataSourceScope
{
public:
    explicit DataSourceScope(DataRootProvider roots)
        : Roots(std::move(roots))
    {
    }

    DataSourceScope(const DataSourceScope&) = delete;
    DataSourceScope& operator=(const DataSourceScope&) = delete;

    [[nodiscard]] DataSourceReader Reader() &
    {
        if (!Roots)
            return {};
        return [this](std::string_view path) -> DataSourceRead {
            auto [entry, added] = Read.try_emplace(std::string(path));
            if (added)
                entry->second = Roots(path);
            const DataSourceRoot& read = entry->second;
            return { read.Root ? &*read.Root : nullptr, read.Problem };
        };
    }

private:
    DataRootProvider Roots;
    std::unordered_map<std::string, DataSourceRoot> Read;
};
