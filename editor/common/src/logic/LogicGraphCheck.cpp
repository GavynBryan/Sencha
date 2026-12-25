#include "logic/LogicGraphCheck.h"

#include "data/DataDocumentStore.h"
#include "data/DataPath.h"
#include "data/JsonObjectEdit.h"
#include "logic/LogicGraphOutline.h"

#include <assets/data/DataAssetCache.h>
#include <logic/graph/LogicGraphCompiler.h>
#include <logic/graph/LogicGraphDesc.h>

#include <array>
#include <cctype>
#include <format>
#include <memory>
#include <optional>

namespace
{
// A problem begins with the place it is at: "fight/lunge condition 1: ...".
struct NamedPlace
{
    std::string Said;
    std::string Path;
};

void AppendPlaces(const JsonValue& owner, std::string_view list, const std::string& path, std::string_view before,
                  std::string_view after, std::vector<NamedPlace>& into)
{
    const JsonValue* elements = FindMember(owner, list);
    if (elements == nullptr || !elements->IsArray())
        return;
    for (std::size_t i = 0; i < elements->AsArray().size(); ++i)
        if (const std::string key = ReadMemberString(elements->AsArray()[i], "key"); !key.empty())
            into.push_back({ std::format("{}{}{}", before, key, after), std::format("{}.{}[{}]", path, list, i) });
}

std::vector<NamedPlace> PlacesIn(const JsonValue& data)
{
    const std::string root(kDataPathRoot);
    std::vector<NamedPlace> places;
    AppendPlaces(data, "variables", root, "variable '", "'", places);
    std::vector<NamedPlace> states;
    AppendPlaces(data, "states", root, {}, "/", states);
    for (const NamedPlace& state : states)
    {
        const JsonValue* said = FindDataValue(data, state.Path);
        AppendPlaces(*said, kLogicFlowSteps, state.Path, state.Said, {}, places);
        AppendPlaces(*said, kLogicStateHolds, state.Path, state.Said, {}, places);
        AppendPlaces(*said, kLogicStateExits, state.Path, state.Said + "exit '", "'", places);
    }
    places.insert(places.end(), states.begin(), states.end());
    return places;
}

// Whether `message` is about the place `said`, and not one whose name only begins the same.
bool IsAbout(std::string_view message, std::string_view said)
{
    if (!message.starts_with(said))
        return false;
    const char next = message.size() > said.size() ? message[said.size()] : ':';
    return said.back() == '/' || said.back() == '\'' || (std::isalnum(static_cast<unsigned char>(next)) == 0 && next != '_');
}

DataValidationError Placed(std::string message, std::span<const NamedPlace> places)
{
    for (const NamedPlace& place : places)
        if (IsAbout(message, place.Said))
            return { place.Path, std::move(message) };
    return { std::string(kDataPathRoot), std::move(message) };
}

// The data `graph` names, and what the graphs among it name, as their documents stand. Nothing is loaded, since a
// scene they spawn may not load here. Of anything but a graph the compiler asks only the subtype.
void ReadDataNamed(const LogicGraphDesc& graph, const DataDocumentStore& documents, DataAssetCache& into)
{
    for (const AssetRef& declared : graph.Dependencies)
    {
        const AssetRef named = documents.Current(declared);
        if (named.Type != AssetType::Data || into.Find(declared.Path).IsValid() || documents.IsAbstract(named.Path))
            continue;
        std::optional<JsonValue> data = documents.ComposedData(named.Path);
        if (!data)
            continue;
        const std::string subtype = documents.SubtypeOf(named.Path);
        auto authored = std::make_shared<const JsonValue>(std::move(*data));
        if (subtype != kLogicGraphType)
        {
            (void)into.Register(declared.Path, subtype, std::move(authored));
            continue;
        }
        auto run = std::make_shared<LogicGraphDesc>();
        std::vector<std::string> itsOwn;
        if (!ReadLogicGraph(*authored, {}, *run, itsOwn))
            continue;
        (void)into.Register(declared.Path, subtype,
                            std::make_shared<const LogicGraphAsset>(
                                LogicGraphAsset{ .Graph = run, .Authored = std::move(authored) }));
        ReadDataNamed(*run, documents, into);
    }
}
} // namespace

std::vector<DataValidationError> CheckLogicGraph(const JsonValue& data, std::string_view path, const World& names,
                                                 const AssetRegistry& assets, const DataDocumentStore& documents)
{
    std::vector<std::string> messages;
    LogicGraphDesc graph;
    if (ReadLogicGraph(data, {}, graph, messages))
    {
        DataAssetCache named;
        ReadDataNamed(graph, documents, named);
        CompiledLogicGraph compiled;
        (void)CompileLogicGraph(graph, path, LogicStepEnvironmentOf(names, &assets, &named), compiled, messages);
    }
    const std::vector<NamedPlace> places = PlacesIn(data);
    std::vector<DataValidationError> problems;
    for (std::string& message : messages)
        problems.push_back(Placed(std::move(message), places));
    return problems;
}
