#pragma once

#include <authored/AuthoredEvaluator.h>
#include <logic/graph/LogicGraphHistory.h>
#include <logic/graph/LogicGraphRun.h>
#include <logic/steps/LogicStepRun.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

class AuthoredEventDispatcher;
class AuthoredQueryDispatcher;
class GameplayTagRegistry;
class VerbDispatcher;
class World;

// What a graph runs against in one tick.
struct LogicGraphHost
{
    World& Entities;
    VerbDispatcher& Verbs;
    AuthoredEventDispatcher& Events;
    const AuthoredQueryDispatcher* Queries = nullptr;
    const GameplayTagRegistry* Tags = nullptr;
    std::uint64_t Tick = 0;
    double TickSeconds = 0.0;

    [[nodiscard]] std::int64_t Now() const { return static_cast<std::int64_t>(Tick); }
};

// Storage every graph uses in turn, so that a steady tick allocates nothing.
struct LogicGraphScratch
{
    AuthoredEvaluator Evaluator;
    // Where a flow's steps wrote, and what they did.
    std::vector<std::uint32_t> Written;
    std::vector<LogicStepRan> Ran;
    std::vector<LogicConditionSettled> Settled;
    // What the state it is going to holds.
    struct WantedHold
    {
        std::vector<CompiledAuthoredValue> Given;
        std::optional<AuthoredAbsence> Missing;
    };
    std::vector<WantedHold> Wanted;
    // Appended to with everything a graph does.
    std::vector<LogicGraphRecord> Records;
};

// Runs one tick of `run`, starting it when it has not started. Answers how many steps ran.
// The order of what happens in it is in docs/gameplay/logic-graphs.md, "One tick".
std::size_t TickLogicGraph(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch);

// Lets go of everything it holds and leaves nothing of it running.
void StopLogicGraph(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch);

// Appends where everything in it is to what it did, for a history that begins here.
void RecordWhereLogicGraphIs(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch);

// Whether something in it would act on `heard`, were it to run now.
[[nodiscard]] bool LogicGraphWouldAct(LogicGraphRun& run, const LogicHeardEvent& heard, const LogicGraphHost& host,
                                      LogicGraphScratch& scratch);

// Whether anything in it listens for `heard` where it happened, now or in another state. Not known where that rests on
// a value this machine was not told.
[[nodiscard]] ConditionAnswer LogicGraphListensFor(LogicGraphRun& run, const LogicHeardEvent& heard,
                                                   const LogicGraphHost& host, LogicGraphScratch& scratch);
