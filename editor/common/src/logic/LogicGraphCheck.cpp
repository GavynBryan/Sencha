#include "logic/LogicGraphCheck.h"

#include "data/DataPath.h"
#include "data/JsonObjectEdit.h"
#include "logic/LogicGraphOutline.h"

#include <assets/runtime/RuntimeAssets.h>
#include <logic/graph/LogicGraphCompiler.h>

#include <array>
#include <cctype>
#include <format>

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

LogicGraphProblem Placed(std::string message, std::span<const NamedPlace> places)
{
    for (const NamedPlace& place : places)
        if (IsAbout(message, place.Said))
            return { place.Path, std::move(message) };
    return { std::string(kDataPathRoot), std::move(message) };
}

// The graphs it runs, loaded for as long as this is kept.
std::vector<DataAssetCacheHandle> LoadGraphsRun(const LogicGraphDesc& graph, RuntimeAssets& assets)
{
    std::vector<DataAssetCacheHandle> loaded;
    for (const AssetRef& named : graph.Dependencies)
        if (named.Type == AssetType::Data)
            loaded.push_back(assets.DataAssets.AcquireOwned(named.Path));
    return loaded;
}
} // namespace

std::vector<LogicGraphProblem> CheckLogicGraph(const JsonValue& data, std::string_view path, const World& names,
                                               RuntimeAssets& assets)
{
    std::vector<std::string> messages;
    LogicGraphDesc graph;
    if (ReadLogicGraph(data, {}, graph, messages))
    {
        const std::vector<DataAssetCacheHandle> run = LoadGraphsRun(graph, assets);
        CompiledLogicGraph compiled;
        (void)CompileLogicGraph(graph, path, LogicStepEnvironmentOf(names, &assets.Registry, &assets.DataAssets),
                                compiled, messages);
    }
    const std::vector<NamedPlace> places = PlacesIn(data);
    std::vector<LogicGraphProblem> problems;
    for (std::string& message : messages)
        problems.push_back(Placed(std::move(message), places));
    return problems;
}
