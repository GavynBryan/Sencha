#pragma once

#include <authored/AuthoredEvaluator.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbRegistry.h>
#include <core/containers/BoundedRing.h>
#include <ecs/EntityId.h>
#include <logic/graph/CompiledLogicGraph.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

enum class LogicGraphDid : std::uint8_t
{
    Started,
    // It goes on from where a save or its zone had it, or from before an edit.
    CameBack,
    // `State`, of the part's.
    EnteredState,
    // `Step`, which went on by `Exit`; or failed, and `Answer` says why.
    RanStep,
    // `Condition` was asked by `Step`, for its `Exit` when that is not the first, and did not say yes.
    ConditionSettled,
    // What `Step`, or `Exit` of `State`, listens for came, and `Condition` did not say yes.
    TurnedEventAway,
    // `Step` is a wait, over by `Exit`.
    BeganToWait,
    WentOn,
    // The flow at `Step` was ended from outside it; `Stopped` says by what.
    FlowStopped,
    // `Step` runs a graph, which had not ended when another flow came to it. That flow ended.
    FoundItRunning,
    // `Step` holds something, and what it holds is over or could not be had.
    HoldCompleted,
    HoldFailed,
    // `Exit` of the state it was in.
    LeftState,
    // Slot number `Exit` was not given, or was given more than it takes.
    SlotEmpty,
    SlotOverfull,
    Ended,
    // The tick's steps ran out before its turn.
    PutOff,
};

// What ended a flow that had not come to its own end.
enum class LogicFlowStopped : std::uint8_t
{
    StateLeft,
    GraphEnded,
    // Of the flows its `first_of` started.
    AnotherWasFirst,
    BeganAgain,
    // Its entity or its asset changed, or this machine runs graphs no more.
    GraphStopped,
};

// One thing a graph did.
struct LogicGraphRecord
{
    std::uint64_t Tick = 0;
    EntityId Self{};
    // Kept, so what an edited or unloaded graph did can still be told.
    std::shared_ptr<const CompiledLogicGraph> Graph{};
    LogicGraphDid Did = LogicGraphDid::Started;
    std::uint16_t Part = 0;
    std::uint16_t State = kNoLogicState;
    std::uint16_t Step = kNoLogicStep;
    std::uint16_t Exit = 0;
    bool Failed = false;
    VerbAnswer Answer{};
    VerbId Verb{};
    // In the graph's table, and its place in the list it was asked in.
    std::uint16_t Condition = 0;
    std::uint16_t ConditionPlace = 0;
    ConditionAnswer Said = ConditionAnswer::Yes;
    LogicFlowStopped Stopped = LogicFlowStopped::StateLeft;
};

inline constexpr std::size_t kLogicGraphHistory = 4096;
using LogicGraphHistory = BoundedRing<LogicGraphRecord>;

// What a line calls a condition: its name, or its place in its list.
[[nodiscard]] std::string LogicConditionName(const CompiledAuthoredCondition& condition, std::size_t place);
[[nodiscard]] std::string_view ConditionAnswerText(ConditionAnswer answer);

// One line: where in the graph it was, what it did, and why.
[[nodiscard]] std::string DescribeLogicGraphRecord(const LogicGraphRecord& record, const VerbRegistry& verbs);
