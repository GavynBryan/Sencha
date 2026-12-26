#include "data/DeclaredParameters.h"

#include "data/DataDocumentStore.h"
#include "data/DataPath.h"

#include <core/assets/AssetRefCodec.h>
#include <core/metadata/DataSchema.h>

#include <format>
#include <optional>

std::string DeclaredParameters::AssetNamedBy(const JsonValue& record, const DataFieldSchema& list) const
{
    const JsonValue* named = FindDataValue(record, std::format("{}.{}", kDataPathRoot, list.Reference.ParametersOf));
    const std::optional<AssetRef> ref = named != nullptr ? AssetRefFromJson(*named) : std::nullopt;
    return ref ? Store.Current(*ref).Path : std::string{};
}

const DeclaredParameters::Reading* DeclaredParameters::Of(std::string_view virtualPath) const
{
    if (ReadAt != Store.Revision())
    {
        ByAsset.clear();
        ReadAt = Store.Revision();
    }
    if (!Store.IsRegistered(virtualPath))
        return nullptr;
    auto held = ByAsset.find(virtualPath);
    if (held == ByAsset.end())
        held = ByAsset.emplace(std::string(virtualPath), Read(virtualPath)).first;
    return &held->second;
}

DeclaredParameters::Reading DeclaredParameters::Read(std::string_view virtualPath) const
{
    Reading reading;
    const std::optional<JsonValue> data = Store.ComposedData(virtualPath);
    if (!data)
        reading.Error = "the file cannot be read";
    else
        (void)ReadDeclaredParameters(*data, reading.Parameters, reading.Error);
    return reading;
}
