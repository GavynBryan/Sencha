#include "RunningLogicGraphs.h"

#include <app/LogicGraphCommands.h>

namespace
{
constexpr std::string_view kSignalsTwice = R"({"states": [
    {"key": "shut", "steps": [{"key": "told", "on_signal": "Test.Red", "next": "go"}, {"key": "go", "go_to": "open"}]},
    {"key": "open"}]})";

std::string Printed(const ConsoleResult& result)
{
    std::string lines;
    for (const ConsoleOutputEntry& entry : result.Output)
        lines += entry.Text + "\n";
    return lines;
}

std::vector<std::string> Naming(EntityId entity)
{
    return { std::format("{}:{}", entity.Index, entity.Generation) };
}
} // namespace

TEST(LogicGraphCommands, WaitingTellsOfOneGraphOrOfAll)
{
    RunningLogicGraphs world;
    const EntityId first = world.Place(kSignalsTwice);
    const EntityId second = world.Place(kSignalsTwice);
    const EntityId other = world.Entities.CreateEntity();
    world.Tick();
    (void)world.Signal(second);
    world.Tick();

    const ConsoleResult all = RunGraphWaitingCommand(*world.System, world.Entities, {});
    EXPECT_TRUE(all.Succeeded());
    EXPECT_TRUE(Printed(all).contains("is in state shut") && Printed(all).contains("is in state open")) << Printed(all);
    const ConsoleResult one = RunGraphWaitingCommand(*world.System, world.Entities, Naming(first));
    EXPECT_TRUE(Printed(one).contains("is in state shut") && !Printed(one).contains("is in state open")) << Printed(one);

    EXPECT_EQ(RunGraphWaitingCommand(*world.System, world.Entities, Naming(other)).Status, ConsoleStatus::ExecutionFailed);
    const std::vector<std::string> nobody{ "nobody" };
    EXPECT_FALSE(RunGraphWaitingCommand(*world.System, world.Entities, nobody).Succeeded());
    const std::vector<std::string> tooMany{ "1:1", "2:1" };
    EXPECT_TRUE(Printed(RunGraphWaitingCommand(*world.System, world.Entities, tooMany)).contains("usage"));
}

TEST(LogicGraphCommands, HistoryTellsTheNewestOfOneGraphOrOfAllAndHowManyItLeftOut)
{
    RunningLogicGraphs world;
    EXPECT_FALSE(RunGraphHistoryCommand(*world.System, world.Entities, {}).Succeeded()) << "nothing has run";
    const EntityId quiet = world.Place(kSignalsTwice);
    const EntityId busy = world.Place(R"({"states": [
        {"key": "tick", "steps": [{"key": "begin", "on_enter": true, "next": "go"}, {"key": "go", "go_to": "tock"}]},
        {"key": "tock", "steps": [{"key": "begin", "on_enter": true, "next": "go"}, {"key": "go", "go_to": "tick"}]}]})");
    world.Tick(120);

    const ConsoleResult ofQuiet = RunGraphHistoryCommand(*world.System, world.Entities, Naming(quiet));
    EXPECT_TRUE(Printed(ofQuiet).contains("started")) << Printed(ofQuiet);
    EXPECT_FALSE(Printed(ofQuiet).contains("tock"));

    const ConsoleResult ofBusy = RunGraphHistoryCommand(*world.System, world.Entities, Naming(busy));
    ASSERT_EQ(ofBusy.Output.size(), 101u);
    EXPECT_TRUE(ofBusy.Output.front().Text.contains("earlier entries are not shown")) << ofBusy.Output.front().Text;
    EXPECT_TRUE(ofBusy.Output.back().Text.contains(std::format("tick {}", world.Clock.GetTickIndex())))
        << ofBusy.Output.back().Text;
}
