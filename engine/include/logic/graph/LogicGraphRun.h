#pragma once

#include <authored/AuthoredOccurrence.h>
#include <authored/AuthoredValue.h>
#include <authored/AuthoredCondition.h>
#include <core/containers/ListPool.h>
#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <logic/EntitySlots.h>
#include <logic/graph/CompiledLogicGraph.h>
#include <logic/steps/LogicStepRun.h>
#include <world/identity/PersistableRef.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

// Everything one running graph keeps from tick to tick. Sized as it starts, from what
// its compiled form counted. docs/gameplay/logic-graphs.md, "Running".

inline constexpr std::uint16_t kNoLogicFlow = 0xFFFF;
// Ticks are signed: what a save brings back may have begun longer ago than this process has run.
inline constexpr std::int64_t kNoLogicTick = std::numeric_limits<std::int64_t>::max();
inline constexpr std::uint64_t kNoLogicEvent = std::numeric_limits<std::uint64_t>::max();

// One of the graphs in the table, for one instance of the frame it is in.
struct LogicPartRun
{
    enum class Status : std::uint8_t
    {
        Idle,
        Running,
        Ended,
    };

    Status Is = Status::Idle;
    std::uint16_t Part = 0;
    std::uint16_t Instance = 0;
    // The flow whose step runs it; none for the graph itself.
    std::uint16_t RunBy = kNoLogicFlow;
    std::uint16_t State = kNoLogicState;
    std::int64_t Entered = kNoLogicTick;
    // When it last changed its state: once a tick, however often it is started again in it.
    std::int64_t Changed = kNoLogicTick;
    // Whoever is responsible for its being in this state.
    PersistableRef Instigator{};
};

struct LogicFlow
{
    enum class Status : std::uint8_t
    {
        Free,
        // It runs `At` next.
        Ready,
        // `At` is a wait.
        Waiting,
        // `At` started flows, or a graph, that have not ended.
        Joining,
        // It goes to `GoesTo` once its graph may change its state again.
        Leaving,
    };

    Status Is = Status::Free;
    std::uint16_t At = kNoLogicStep;
    // The start it began at; none for a flow that another started.
    std::uint16_t Began = kNoLogicStep;
    // Which of the run's parts it is in.
    std::uint16_t Part = 0;
    std::uint16_t Instance = 0;
    std::uint16_t Parent = kNoLogicFlow;
    std::uint16_t Branch = 0;
    std::uint16_t GoesTo = kNoLogicState;
    // How many flows it started and waits for, and its place in the list they work through.
    std::uint16_t Children = 0;
    std::uint16_t ListAt = 0;
    // The list it works through one at a time, as it was when the flow came to it.
    std::vector<AuthoredValue> List{};
    // Counts up with each flow begun: flows run in this order.
    std::uint64_t Order = 0;
    // Waiting: since which tick, for a time until when on the run's own clock, and
    // after which event when it was one that brought it here.
    std::int64_t Since = 0;
    std::uint64_t Until = 0;
    std::uint64_t After = kNoLogicEvent;
    PersistableRef Instigator{};
};

struct LogicHold
{
    enum class Status : std::uint8_t
    {
        Free,
        // What it is on is not here, or cannot be told yet.
        Waiting,
        Held,
        Completed,
        Failed,
    };

    Status Is = Status::Free;
    // To be let go with every other marked one, or kept through a change of state.
    bool Going = false;
    bool Kept = false;
    // Its lease's number: it goes with the lease when that moves from one state's hold to the next's.
    std::uint16_t Number = 0;
    std::uint16_t Step = kNoLogicStep;
    std::uint16_t Instance = 0;
    std::uint16_t Part = 0;
    // The flow that holds it; none for the state.
    std::uint16_t Flow = kNoLogicFlow;
    PersistableRef Instigator{};
    // What its verb is given, as it was when the hold was reached. Empty until it could all be read.
    std::vector<CompiledAuthoredValue> Given{};
};

// An event that was announced, kept until the graph has run past it.
struct LogicHeardEvent
{
    HeldOccurrence Occurrence;
    // Of the entity it happened at, which may have ended since.
    PersistentEntityId SourceIdentity;
    std::int64_t Tick = 0;
    std::uint64_t Serial = 0;
};

struct LogicGraphRun
{
    LogicGraphRun(EntityId self, PersistentEntityId identity)
        : Self(self)
        , Identity(identity)
    {
    }

    EntityId Self;
    PersistentEntityId Identity;
    std::shared_ptr<const CompiledLogicGraph> Graph;

    // Ticks it has run: one that is asleep, or put off, does not run its waits down.
    std::uint64_t Now = 0;
    std::uint64_t NextOrder = 0;
    std::uint64_t NextSerial = 0;
    // Counts up with everything it does, so that whoever tells of it knows when to tell again.
    std::uint64_t Changes = 0;
    std::vector<AuthoredValue> Values;
    // On a machine that is only told how far it has got: the places of values it was not told, ascending.
    std::vector<std::uint32_t> Untold;
    std::vector<LogicPartRun> Parts;
    std::vector<LogicFlow> Flows;
    std::vector<LogicHold> Holds;
    LogicChoices Choices;
    // What filled its slots last.
    HeldList<EntitySlotLists> Slots;

    std::vector<LogicHeardEvent> Inbox;
    // How many of them were there as this tick began.
    std::size_t Arrived = 0;

    [[nodiscard]] bool IsStarted() const { return !Parts.empty(); }
    [[nodiscard]] bool HasEnded() const { return IsStarted() && Parts.front().Is == LogicPartRun::Status::Ended; }

    [[nodiscard]] const CompiledLogicGraphPart& PartOf(const LogicPartRun& part) const
    {
        return Graph->Parts[part.Part];
    }
    [[nodiscard]] const CompiledLogicState& StateOf(const LogicPartRun& part) const
    {
        return PartOf(part).States[part.State];
    }
    [[nodiscard]] const CompiledLogicStep& StepOf(std::uint16_t step) const { return Graph->Table.Steps[step]; }
};

// Room for everything `graph` can need at once, and nothing begun.
void ResetLogicGraphRun(LogicGraphRun& run, std::shared_ptr<const CompiledLogicGraph> graph, std::uint64_t seed);
