#pragma once

#include <authored/VerbInvocation.h>
#include <authored/VerbRegistry.h>
#include <core/containers/BoundedRing.h>
#include <ecs/EntityId.h>
#include <logic/graph/CompiledLogicGraph.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

enum class LogicGraphDid : std::uint8_t
{
    Started,
    // It goes on from where a save or its zone had it, or from before an edit.
    CameBack,
    // `State`, of the part's.
    EnteredState,
    // `Step`, which went on by `Exit`; or failed, and `Answer` says why.
    RanStep,
    // `Step` is a wait.
    BeganToWait,
    WentOn,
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
};

inline constexpr std::size_t kLogicGraphHistory = 4096;
using LogicGraphHistory = BoundedRing<LogicGraphRecord>;

// One line: where in the graph it was, what it did, and why.
[[nodiscard]] std::string DescribeLogicGraphRecord(const LogicGraphRecord& record, const VerbRegistry& verbs);
