#pragma once

#include <core/json/JsonValue.h>
#include <logic/graph/LogicGraphRun.h>
#include <logic/graph/LogicGraphRunner.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AuthoredOccurrencePool;
class VerbDispatcher;
class World;

// Where something in a graph is: the whole way to it, and which of its list it is for
// in each "for each" around it, outermost first.
struct LogicPath
{
    std::string Key;
    std::vector<std::uint16_t> At;
};

// A running graph by the names of its states and steps, so that the same graph can go on
// from it in another process or after an edit. Ticks are counted from the one it was taken in.
// docs/gameplay/logic-graphs.md, "Remembering".
struct LogicGraphSnapshot
{
    struct Part
    {
        // The flow whose step runs it; none for the graph itself, which is the first.
        std::uint16_t RunBy = kNoLogicFlow;
        std::string State;
        std::int64_t Entered = 0;
        PersistableRef Instigator;
    };

    struct Flow
    {
        LogicPath Step;
        // The kind of step it was: another under the same key is another step.
        std::string Kind;
        // It had come to the step and not run it.
        bool Ready = false;
        std::string Began;
        std::uint16_t Part = 0;
        // The flow it was started by, and the first step of the branch it is.
        std::uint16_t Parent = kNoLogicFlow;
        std::string Branch;
        // Set for one that goes to a state in the next tick.
        std::string GoesTo;
        std::uint16_t ListAt = 0;
        std::vector<AuthoredValue> List;
        std::int64_t Since = 0;
        std::uint64_t RemainingTicks = 0;
        // How many of `Events` came before the one that brought it here.
        std::optional<std::uint64_t> Heard;
        PersistableRef Instigator;
    };

    struct Given
    {
        std::string Argument;
        AuthoredValue Is;
    };

    struct Hold
    {
        LogicPath Step;
        std::string Verb;
        LogicHold::Status Is = LogicHold::Status::Waiting;
        std::uint16_t Part = 0;
        std::uint16_t Flow = kNoLogicFlow;
        // What its verb was given besides constants; nothing when that has not been read.
        std::vector<LogicGraphSnapshot::Given> Given;
        PersistableRef Instigator;
        // Its lease, in the process that took it.
        std::uint16_t Lease = 0;
    };

    struct Value
    {
        LogicPath Input;
        AuthoredValue Is;
    };

    struct Choice
    {
        std::string Step;
        LogicChoicePlace Place;
    };

    bool Ended = false;
    // Outer before inner; none for a graph that has not started. Flows are in the order they began.
    std::vector<Part> Parts;
    std::vector<Flow> Flows;
    std::vector<Hold> Holds;
    std::vector<Value> Values;
    std::vector<Choice> Choices;
    std::uint32_t Drawn = 0;
    std::vector<LogicHeardEvent> Events;
    // The graph whose leases `Holds` are, while those are still held; null once it was read from a save.
    std::shared_ptr<const CompiledLogicGraph> Holding;

    [[nodiscard]] bool IsStarted() const { return Ended || !Parts.empty(); }
    [[nodiscard]] bool IsEmpty() const { return !IsStarted() && Events.empty(); }
};

// `now` is the last tick that ran. What the run holds is written as `verbs` says it stands at this moment.
[[nodiscard]] LogicGraphSnapshot SnapshotOf(const LogicGraphRun& run, std::int64_t now, const World& world,
                                            VerbDispatcher& verbs);

// Goes on from `snapshot` in `run`, which was reset to the graph as it is now, before the run's next tick.
// A flow whose step is gone starts its state again, and a state that is gone starts its graph again:
// `restarts` says which and why. A lease that asks for what it did is kept, and any other let go.
void GoOnFromSnapshot(LogicGraphRun& run, const LogicGraphSnapshot& snapshot, const LogicGraphHost& host,
                      LogicGraphScratch& scratch, std::vector<std::string>& restarts);

[[nodiscard]] JsonValue SavedFormOfSnapshot(const LogicGraphSnapshot& snapshot, const World& world);
// Nothing when it does not read. An event that is no longer declared is left out.
[[nodiscard]] std::optional<LogicGraphSnapshot> SnapshotFromSavedForm(const JsonValue& saved,
                                                                      AuthoredOccurrencePool& pool, const World& world);
