#include "data/DeclaredParameters.h"

#include "data/DataDocumentStore.h"

const std::vector<AuthoredParameter>* DeclaredParameters::Of(std::string_view virtualPath) const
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
    return held->second ? &*held->second : nullptr;
}

std::optional<std::vector<AuthoredParameter>> DeclaredParameters::Read(std::string_view virtualPath) const
{
    const std::optional<JsonValue> data = Store.ComposedData(virtualPath);
    std::vector<AuthoredParameter> declared;
    std::string error;
    if (!data || !ReadDeclaredParameters(*data, declared, error))
        return std::nullopt;
    return declared;
}
