#pragma once

#include <assets/data/DataAssetTypeRegistry.h>
#include <authored/AuthoredDataRead.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// A structured-data asset type declared by annotating the struct it compiles to:
// SENCHA_DATA_TYPE gives its name and version, and the generated companion its
// schema and reader. Docs: docs/gameplay/authored-api.md, "Data types".
template<typename T>
struct DataTypeDefinition;

template<typename T>
concept IsDataType = requires {
    DataTypeDefinition<T>::TypeName;
    DataTypeDefinition<T>::Version;
} && AuthoredDataRecord<T>;

// Where an asset's data sits in its file, for the paths errors name.
inline constexpr std::string_view kDataTypeAssetPath = "$.data";

// Empty when `data` satisfies `schema`, otherwise its problems with their paths
// below `at`.
[[nodiscard]] std::string CheckDataTypeValue(const JsonValue& data, const DataSchema& schema, std::string_view at);

template<IsDataType T>
[[nodiscard]] DataSchema DataTypeSchema()
{
    DataSchema schema;
    schema.TypeName = std::string(DataTypeDefinition<T>::TypeName);
    schema.DisplayName = std::string(DataTypeDefinition<T>::DisplayName);
    schema.Description = std::string(DataTypeDefinition<T>::Description);
    schema.Root.DisplayName = schema.DisplayName;
    AuthoredValueTraits<T>::Describe(schema.Root);
    return schema;
}

// Checks `data` against the type's schema, then reads it. False with `error`
// naming the member when either fails or when the type's Finish refuses it. `at`
// is where `data` sits, for a value held somewhere other than an asset's data.
template<IsDataType T>
[[nodiscard]] bool ReadDataType(const JsonValue& data, T& out, std::string& error,
                                std::vector<AssetRef>* dependencies = nullptr,
                                std::string_view at = kDataTypeAssetPath)
{
    error = CheckDataTypeValue(data, DataTypeSchema<T>(), at);
    if (!error.empty())
        return false;
    out = T{};
    AuthoredDataReading reading;
    reading.Path = std::string(at);
    if (!AuthoredValueTraits<T>::ReadData(data, out, reading))
    {
        error = std::move(reading.Error);
        return false;
    }
    if (dependencies != nullptr)
        *dependencies = std::move(reading.Dependencies);
    return true;
}

template<IsDataType T>
[[nodiscard]] DataAssetCompileResult CompileDataType(const JsonValue& data)
{
    DataAssetCompileResult result;
    auto value = std::make_shared<T>();
    if (ReadDataType(data, *value, result.Error, &result.Dependencies))
        result.Value = std::move(value);
    else
        result.Dependencies.clear();
    return result;
}

// Both halves or neither: a type whose schema is refused is taken back out.
template<IsDataType T>
bool RegisterDataType(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    const std::string name(DataTypeDefinition<T>::TypeName);
    if (!types.Register({ name, DataTypeDefinition<T>::Version, &CompileDataType<T> }))
        return false;
    if (schemas.Register(DataTypeSchema<T>()))
        return true;
    (void)types.Unregister(name);
    return false;
}

template<IsDataType T>
void UnregisterDataType(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (types.Unregister(DataTypeDefinition<T>::TypeName))
        (void)schemas.Unregister(DataTypeDefinition<T>::TypeName);
}
