#include <assets/data/DataSourceScope.h>

#include <core/json/JsonParser.h>

#include <cstddef>
#include <format>
#include <vector>

DataSourceRoot ReadDataSource(const AssetRecord* record)
{
    if (record == nullptr || record->Type != AssetType::Data)
        return { std::nullopt, "does not exist" };
    std::vector<std::byte> bytes;
    if (std::string why; !ReadAssetBytes(*record, bytes, why))
        return { std::nullopt, "could not be read: " + why };
    JsonParseError error;
    std::optional<JsonValue> root =
        JsonParse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &error);
    if (!root.has_value())
        return { std::nullopt, std::format("is not valid JSON (at {}: {})", error.Position, error.Message) };
    return { std::move(root), {} };
}
