// Timings are printed, not asserted: a Debug build's numbers describe a shape. What is asserted is
// that every graph had its turn, since a bench that put work off measured something else.

#include "AllocationCounter.h"
#include "RunningLogicGraphs.h"

#include <chrono>
#include <cstdio>

namespace
{
constexpr int kTicksMeasured = 50;

struct Tables
{
    const char* Name;
    int Graphs;
    std::string Graph;
};

std::string OneStateDoing(std::string_view more)
{
    return std::format(R"({{"variables": [{{"key": "n", "type": "number", "starts": 1}}], "states": [{{"key": "only", {}}}]}})", more);
}

// `flows` of them, each from its own start to a step that says `waits`.
std::string FlowsThatWait(int flows, std::string_view waits)
{
    std::string steps;
    for (int i = 0; i < flows; ++i)
        steps += std::format(R"({}{{"key": "start_{}", "on_enter": true, "next": "wait_{}"}}, {{"key": "wait_{}", {}}})",
                             i == 0 ? "" : ", ", i, i, i, waits);
    return OneStateDoing(std::format(R"("steps": [{}])", steps));
}

// Sets a variable `steps` times every tick.
std::string StepsEveryTick(int steps)
{
    std::string all = R"({"key": "start", "on_enter": true, "next": "set_0"})";
    for (int i = 0; i < steps; ++i)
        all += std::format(R"(, {{"key": "set_{}", "set": "n", "to": {}, "next": "{}"}})", i, i,
                           i + 1 < steps ? std::format("set_{}", i + 1) : "pause");
    all += R"(, {"key": "pause", "wait": 0.1, "next": "set_0"})";
    return OneStateDoing(std::format(R"("steps": [{}])", all));
}

void Measure(const Tables& tables)
{
    using Clock = std::chrono::steady_clock;
    RunningLogicGraphs world;
    world.Doors.Ready = false;
    ASSERT_EQ(world.Load("asset://graphs/bench.sdata", tables.Graph), "") << tables.Name;
    for (int i = 0; i < tables.Graphs; ++i)
        (void)world.PlaceLoaded("asset://graphs/bench.sdata");
    // The first tick starts them all, which may well take more than one.
    const auto starting = Clock::now();
    world.Tick();
    const auto started = Clock::now();
    world.Tick(10);

    const LogicGraphCounters before = world.System->Counters();
    const std::size_t allocations = AllocationCount();
    const auto from = Clock::now();
    world.Tick(kTicksMeasured);
    const double micros = std::chrono::duration<double, std::micro>(Clock::now() - from).count() / kTicksMeasured;
    const std::size_t allocated = AllocationCount() - allocations;
    const LogicGraphCounters& after = world.System->Counters();
    const std::uint64_t steps = (after.Steps - before.Steps) / kTicksMeasured;
    std::printf("[graph bench] %-36s %5d graphs  tick %9.1f us  %8.1f ns a graph  %5llu steps  %6.1f ns a step  "
                "first tick %9.1f us\n",
                tables.Name, tables.Graphs, micros, micros * 1000.0 / tables.Graphs,
                static_cast<unsigned long long>(steps), steps != 0 ? micros * 1000.0 / static_cast<double>(steps) : 0.0,
                std::chrono::duration<double, std::micro>(started - starting).count());
    EXPECT_EQ(after.PutOff, before.PutOff) << tables.Name;
    EXPECT_EQ(after.EventsRefused, before.EventsRefused) << tables.Name;
    EXPECT_EQ(allocated, 0u) << tables.Name;
}
} // namespace

TEST(LogicGraphBench, ATickCostsWhatRunsAndWhatIsAsked)
{
    for (const Tables& tables : {
             Tables{ "waits for an event", 1000, FlowsThatWait(1, R"("wait_for": "logic.signalled")") },
             Tables{ "waits a while", 1000, FlowsThatWait(1, R"("wait": 100000)") },
             Tables{ "asks one condition", 1000, FlowsThatWait(1, R"("wait_until": [{"query": "test.ready"}])") },
             Tables{ "asks 64 conditions, in 64 flows", 60, FlowsThatWait(64, R"("wait_until": [{"query": "test.ready"}])") },
             Tables{ "runs 4 steps", 1000, StepsEveryTick(3) },
             Tables{ "runs nearly the whole tick's steps", 16, StepsEveryTick(250) } })
        Measure(tables);
}
