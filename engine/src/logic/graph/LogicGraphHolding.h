#pragma once

#include "LogicGraphMemory.h"

#include <authored/LeaseKeys.h>
#include <logic/graph/LogicGraphRunner.h>
#include <logic/graph/LogicGraphSnapshot.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct CompiledVerbCall;

struct LogicLeaseAsked
{
    const CompiledVerbBinding& Binding;
    const std::vector<CompiledAuthoredValue>& Given;
};

// Whether both ask one verb for the same thing.
[[nodiscard]] bool AsksForTheSameLease(const LogicLeaseAsked& left, const LogicLeaseAsked& right);

// What a hold's verb was given before, by argument, and by which steps; those are null when only the values are known.
struct LogicHoldBefore
{
    const CompiledLogicSteps* Steps = nullptr;
    const CompiledVerbCall* Call = nullptr;
    const std::vector<LogicGraphSnapshot::Given>& Given;
};

// How something `run` holds stands at this moment, which the run may not have looked at yet. What has lost
// the entity it was on is still to be taken again, and so is Held.
[[nodiscard]] LogicHold::Status HoldStatusNow(const LogicGraphRun& run, const LogicHold& hold, const World& world,
                                              VerbDispatcher& verbs);

// What a running graph holds: taking it, looking how it stands, and letting it go.
// docs/gameplay/logic-graphs.md, "Holding".
class LogicGraphHolding
{
public:
    LogicGraphHolding(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch);

    // Takes what a flow has come to hold, letting go of it first when it holds it already.
    LogicHold::Status TakeForFlow(std::uint16_t step, std::uint16_t flow);
    // Lets go of what the part's last state held and `state` does not, then takes the rest of
    // what `state` holds. What both hold is never let go.
    void HoldForState(std::uint16_t part, const CompiledLogicState& state);
    // The hold of a state's `step`, made that part's; none when it is taken already.
    [[nodiscard]] LogicHold* ClaimForState(std::uint16_t part, std::uint16_t step);

    // Gives `hold` what it was given `before`, reading anew only what now comes from somewhere else.
    // False when it then asks for something else than it did. False too when that cannot be read yet: it is a
    // new thing to hold then, and all of it is read anew.
    bool GiveAsBefore(LogicHold& hold, const LogicHoldBefore& before);

    // How everything the part holds stands, for a history that begins here.
    void RecordStanding(std::uint16_t part);

    // Tries again what waits, and asks what is held how it stands.
    void Look();

    // What `step` holds, seen from `place`.
    [[nodiscard]] const LogicHold& HoldOf(std::uint16_t step, LogicPlace place) const;

    // Whoever ends marks what is to go with it; LetGo then does it, newest first.
    void MarkFlow(std::uint16_t flow);
    void MarkPart(std::uint16_t part);
    // What is held until `step` has ended.
    void MarkUntil(std::uint16_t step, LogicPlace place);
    void LetGo();

    // Every lease it has whose number is not one of `kept`.
    void LetGoOfOthers(std::span<const std::uint16_t> kept);

    // What a flow that has ended still holds goes to the one it was started by, or to the state.
    void PassOn(std::uint16_t flow, std::uint16_t to);

private:
    [[nodiscard]] std::optional<AuthoredAbsence> ReadInput(const CompiledAuthoredValue& input, LogicPlace place,
                                                           AuthoredValue& out);
    // Why something it is given could not be read, when that is so.
    std::optional<AuthoredAbsence> ReadGiven(std::uint16_t step, LogicPlace place, std::vector<CompiledAuthoredValue>& out);
    void ReadWanted(std::uint16_t part, const CompiledLogicState& state);
    // The hold of the part's last state that does what `wanted` asks of `step`, or null.
    [[nodiscard]] LogicHold* AlreadyHeld(std::uint16_t part, std::uint16_t step,
                                         const LogicGraphScratch::WantedHold& wanted);
    // Takes the lease unless something it is given is `missing`.
    void AcquireUnless(LogicHold& hold, std::optional<AuthoredAbsence> missing);
    void Acquire(LogicHold& hold);
    void TryAgain(LogicHold& hold);
    void Record(const LogicHold& hold, LogicGraphRecord record);
    void Settle(LogicHold& hold, LogicHold::Status status, const VerbAnswer& answer = {});
    // Whether anything it is given names an entity that ended, so waiting for it is no use.
    [[nodiscard]] bool NamesAnEnded(const LogicHold& hold) const;
    [[nodiscard]] VerbInvocationSource SourceFor(const PersistableRef& instigator) const;
    [[nodiscard]] LogicHold& HoldAt(std::uint16_t step, std::uint16_t instance);

    LogicGraphRun& Run;
    const LogicGraphHost& Host;
    LogicGraphScratch& Scratch;
    LeaseKeys Keys;
};
