#include <logic/graph/LogicGraphStore.h>

#include <logic/graph/LogicGraphCompiler.h>
#include <logic/steps/LogicStepCompiler.h>

#include <algorithm>
#include <format>
#include <utility>

std::shared_ptr<const StoredLogicGraph> LogicGraphStore::Use(std::string_view path,
                                                             std::span<const AuthoredParameterValue> settings,
                                                             const Host& host)
{
    const auto found = std::ranges::find_if(Stored, [&](const std::shared_ptr<StoredLogicGraph>& stored) {
        return stored->Path == path && std::ranges::equal(stored->Settings, settings);
    });
    if (found != Stored.end())
        return *found;
    const std::shared_ptr<StoredLogicGraph> stored = Stored.emplace_back(std::make_shared<StoredLogicGraph>());
    stored->Path = path;
    stored->Settings.assign(settings.begin(), settings.end());
    Compile(*stored, host, VocabularyStamp::Of(host.Entities));
    return stored;
}

void LogicGraphStore::Refresh(const Host& host)
{
    std::erase_if(Stored, [](const std::shared_ptr<StoredLogicGraph>& stored) { return stored.use_count() == 1; });
    if (Stored.empty())
        return;
    const VocabularyStamp vocabulary = VocabularyStamp::Of(host.Entities);
    for (const std::shared_ptr<StoredLogicGraph>& stored : Stored)
        if (stored->Vocabulary != vocabulary || !stored->Data.Match(host.DataAssets))
            Compile(*stored, host, vocabulary);
}

void LogicGraphStore::Compile(StoredLogicGraph& stored, const Host& host, const VocabularyStamp& vocabulary)
{
    CompiledLogicGraph graph;
    std::vector<std::string> found;
    const bool compiled =
        CompileLogicGraph(stored.Path, stored.Settings, LogicStepEnvironmentOf(host.Entities, host.Assets, host.DataAssets),
                          graph, found);
    for (const std::string& problem : found)
        Problems.push_back(std::format("'{}': {}", stored.Path, problem));
    stored.Data.Take(host.DataAssets, graph.Data);
    stored.Vocabulary = vocabulary;
    if (!compiled)
        return;
    stored.Graph = std::make_shared<const CompiledLogicGraph>(std::move(graph));
    ++stored.Revision;
}
