#include <app/LogicGraphCommands.h>

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/VocabularyCommands.h>
#include <authored/WorldVocabulary.h>
#include <core/console/ConsoleService.h>
#include <logic/graph/LogicGraphSystem.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistableRef.h>

#include <format>
#include <vector>

namespace
{
// What one command prints; the rest of the history is told of by its number.
constexpr std::size_t kMostHistoryLines = 100;

using GraphCommand = ConsoleResult (*)(LogicGraphSystem&, const World&, std::span<const std::string>);

void RegisterGraphCommand(ConsoleService& console, Engine& engine, const char* name, const char* help,
                          GraphCommand run)
{
    console.Registry().RegisterCommand({
        .Name = name,
        .Owner = "engine",
        .Usage = std::format("{} [entity]", name),
        .Help = help,
        .Examples = { name, std::format("{} 12:1", name) },
        .Flags = ConsoleCommandFlags::Developer,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine, run](ConsoleExecutionContext&, std::span<const std::string> args) {
            LogicGraphSystem* graphs = engine.Schedule().Get<LogicGraphSystem>();
            return graphs != nullptr ? run(*graphs, engine.World().Entities(), args)
                                     : ConsoleResult::Failed("no logic graphs run here");
        },
    });
}
} // namespace

ConsoleResult RunGraphWaitingCommand(LogicGraphSystem& graphs, const World& world, std::span<const std::string> args)
{
    ConsoleResult result;
    EntityId entity;
    if (!args.empty() && !(entity = ConsoleEntityArgument(world, args, "graph.waiting [entity]", result)).IsValid())
        return result;
    const std::vector<std::string> lines = graphs.DescribeWaiting(entity);
    if (lines.empty())
        return ConsoleResult::Failed(entity.IsValid() ? "it runs no logic graph" : "no logic graph is running");
    for (const std::string& line : lines)
        result.Info(line);
    return result;
}

ConsoleResult RunGraphHistoryCommand(const LogicGraphSystem& graphs, const World& world,
                                     std::span<const std::string> args)
{
    ConsoleResult result;
    EntityId entity;
    if (!args.empty() && !(entity = ConsoleEntityArgument(world, args, "graph.history [entity]", result)).IsValid())
        return result;
    std::vector<const LogicGraphRecord*> records;
    graphs.History().ForEach([&](const LogicGraphRecord& record) {
        if (!entity.IsValid() || record.Self == entity)
            records.push_back(&record);
    });
    if (records.empty())
        return ConsoleResult::Failed("no logic graph has done anything here");
    const std::size_t skipped = records.size() - std::min(records.size(), kMostHistoryLines);
    if (skipped > 0)
        result.Info(std::format("{} earlier entries are not shown", skipped));
    const VerbRegistry& verbs = *FindVerbRegistry(world);
    for (std::size_t i = skipped; i < records.size(); ++i)
        result.Info(std::format("tick {} {}: {}", records[i]->Tick, EntityNameForLog(world, records[i]->Self),
                                DescribeLogicGraphRecord(*records[i], verbs)));
    return result;
}

void RegisterLogicGraphCommands(ConsoleService& console, Engine& engine)
{
    RegisterGraphCommand(console, engine, "graph.waiting",
                         "Lists what each logic graph is in the middle of and what it waits for, with how each condition "
                         "stands now.",
                         &RunGraphWaitingCommand);
    RegisterGraphCommand(console, engine, "graph.history",
                         "Lists the last things logic graphs did: the states they entered and left, the steps that ran, "
                         "and what a verb answered.",
                         [](LogicGraphSystem& graphs, const World& world, std::span<const std::string> args) {
                             return RunGraphHistoryCommand(graphs, world, args);
                         });
}
