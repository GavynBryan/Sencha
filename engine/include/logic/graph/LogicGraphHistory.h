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
    // The graph, or the one `Part` is, was ended from outside it; `Stopped` says by what.
    Stopped,
    // `State`, of the part's.
    EnteredState,
    // At `Step`, which a flow begins at, by its `Exit`.
    BeganFlow,
    // `Step`, which went on by `Exit`; or failed, and `Answer` says why.
    RanStep,
    // `Condition` was asked by `Step`, for its `Exit` when that is not the first, and did not say yes.
    ConditionSettled,
    // What `Step`, or `Exit` of `State`, listens for came, and `Condition` did not say yes.
    TurnedEventAway,
    // `Step` is one the flow stays at: a wait, a join, or a graph it runs. It is over by `Exit`.
    BeganToWait,
    WentOn,
    // `Step` is a join, and began the branch that `Exit` leads to.
    StartedBranch,
    // The flow at `Step` was ended from outside it; `Stopped` says by what.
    FlowStopped,
    // `Step` runs a graph, which had not ended when another flow came to it. That flow ended.
    FoundItRunning,
    // `Step` holds something. It has it, or waits until it can, or it is over, or could not be had.
    HoldTaken,
    HoldWaits,
    HoldCompleted,
    HoldFailed,
    // The state it is going to holds the same, and went on holding it.
    HoldPassedOn,
    HoldReleased,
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
    // It was so already, when the graph came back or its state took over what the last one held.
    bool Already = false;
    std::uint16_t Part = 0;
    // Which of the part's frame it was in, for a graph or a step that runs once for each of a list.
    std::uint16_t Instance = 0;
    std::uint16_t State = kNoLogicState;
    std::uint16_t Step = kNoLogicStep;
    std::uint16_t Exit = 0;
    bool Failed = false;
    VerbAnswer Answer{};
    VerbId Verb{};
    // Its place in the list it was asked in.
    std::uint16_t Condition = 0;
    ConditionAnswer Said = ConditionAnswer::Yes;
    LogicFlowStopped Stopped = LogicFlowStopped::StateLeft;
};

inline constexpr std::size_t kLogicGraphHistory = 4096;
using LogicGraphHistory = BoundedRing<LogicGraphRecord>;

// Whether the step failed in a way that ended its flow, whatever its exits lead to.
[[nodiscard]] bool LogicFailureEndedFlow(const LogicGraphRecord& record);

// What a line calls the condition at `place` in its list.
[[nodiscard]] std::string LogicConditionName(std::size_t place);
[[nodiscard]] std::string_view ConditionAnswerText(ConditionAnswer answer);

// One line: where in the graph it was, what it did, and why.
[[nodiscard]] std::string DescribeLogicGraphRecord(const LogicGraphRecord& record, const VerbRegistry& verbs);
