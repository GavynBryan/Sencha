#include "data/DataInheritance.h"

#include "data/DataDocument.h"
#include "data/DataPath.h"

#include <core/assets/AssetRefCodec.h>
#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <format>
#include <set>
#include <utility>

namespace
{
std::string ReportPath(std::string_view path)
{
    return "$" + std::string(path.substr(kDataPathRoot.size()));
}
} // namespace

std::optional<DataInheritance> DataInheritance::Of(const DataDocument& document, const DataSchema& schema)
{
    const CompositionReport* report = document.CompositionResult();
    if (report == nullptr || !document.ComposedData().IsObject())
        return std::nullopt;
    DataInheritance inheritance(*report, document.InheritedData(), schema);
    if (const JsonValue* includes = document.Root().Find("includes"); includes != nullptr && includes->IsArray())
        for (const JsonValue& entry : includes->AsArray())
            if (const std::optional<AssetRef> ref = AssetRefFromJson(entry); ref && !ref->Path.empty())
                inheritance.IncludedPaths.push_back(ref->Path);
    return inheritance;
}

const JsonValue* DataInheritance::InheritedAt(std::string_view path) const
{
    return FindDataValue(*Inherited, Schema->Root, path);
}

const CompositionOrigin* DataInheritance::OriginOf(std::string_view path) const
{
    return FindCompositionOrigin(Report->Provenance, ReportPath(path));
}

bool DataInheritance::StatesWithin(std::string_view path) const
{
    const std::string reported = ReportPath(path);
    const auto isWithin = [&](const std::string& found) { return DataPathIsUnder(found, reported); };
    return std::ranges::any_of(Report->Removed, isWithin)
        || std::ranges::any_of(Report->Provenance, [&](const auto& origin) {
               return origin.second.Layer == CompositionLayer::Local && isWithin(origin.first);
           });
}

bool DataInheritance::IsRemoved(std::string_view path) const
{
    return std::ranges::find(Report->Removed, ReportPath(path)) != Report->Removed.end();
}

std::vector<std::string> DataInheritance::RemovedKeysOf(std::string_view path) const
{
    const std::string under = ReportPath(path) + "{";
    std::vector<std::string> keys;
    for (const std::string& removed : Report->Removed)
    {
        if (!removed.starts_with(under) || !removed.ends_with('}'))
            continue;
        std::string key = removed.substr(under.size(), removed.size() - under.size() - 1);
        if (key.find_first_of(".[{}") == std::string::npos)
            keys.push_back(std::move(key));
    }
    return keys;
}

bool DataInheritance::IsConflicted(std::string_view path) const
{
    const std::string reported = ReportPath(path);
    return std::ranges::any_of(Report->Diagnostics, [&](const CompositionDiagnostic& found) {
        return found.Code == "include_conflict" && found.Path == reported;
    });
}

std::string DataOriginText(const CompositionOrigin& origin)
{
    switch (origin.Layer)
    {
    case CompositionLayer::Local:   return "set here";
    case CompositionLayer::Base:    return std::format("inherited from {}", origin.Asset);
    case CompositionLayer::Include: return std::format("from {}", origin.Asset);
    }
    return {};
}

std::string DataOriginsText(const CompositionProvenance& provenance, std::string_view path)
{
    std::set<std::pair<CompositionLayer, std::string>> origins;
    for (const auto& [at, origin] : provenance)
        if (DataPathIsUnder(at, path))
            origins.emplace(origin.Layer, origin.Asset);
    if (origins.empty())
        if (const CompositionOrigin* above = FindCompositionOrigin(provenance, path))
            origins.emplace(above->Layer, above->Asset);
    std::string text;
    for (const auto& [layer, asset] : origins)
        text += (text.empty() ? "" : ", ") + DataOriginText({ layer, asset });
    return text;
}
