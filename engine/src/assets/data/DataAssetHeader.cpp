#include <assets/data/DataAssetHeader.h>

#include <assets/data/DataDefinitionStaging.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>

#include <optional>

DataAssetHeader ReadDataAssetHeader(std::string_view json)
{
    const std::optional<JsonValue> root = JsonParse(json);
    if (!root.has_value() || !root->IsObject())
        return {};
    const JsonValue* type = root->Find("type");
    return { .Subtype = type != nullptr && type->IsString() ? type->AsString() : std::string{},
             .Abstract = IsAbstractDataDefinition(*root) };
}
