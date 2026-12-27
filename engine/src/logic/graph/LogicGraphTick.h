#pragma once

#include "LogicGraphHearing.h"
#include "LogicGraphHolding.h"

#include <logic/graph/LogicGraphRunner.h>

#include <cstddef>
#include <cstdint>
#include <optional>

struct CompiledLogicJoin;
struct CompiledLogicSlot;
struct CompiledLogicStart;
struct CompiledLogicWait;

// One running graph in one tick. Flows and parts are named by their places in the run.
class LogicGraphTick
{
public:
    LogicGraphTick(LogicGraphRun& run, const LogicGraphHost& host, LogicGraphScratch& scratch);

    std::size_t Do();
    void Stop();
    [[nodiscard]] bool WouldAct(const LogicHeardEvent& heard);

    // Also for whoever brings a graph back.
    void StartPart(std::uint16_t part, std::uint16_t runBy, PersistableRef instigator);
    void EnterState(std::uint16_t part, std::uint16_t state, PersistableRef instigator);
    // To what it starts at.
    void SetVariable(std::uint16_t part, const CompiledLogicVariable& variable);
    // To what the step `flow` is at gives the graph it runs.
    void FillSlot(std::uint16_t flow, const CompiledLogicSlot& slot);
    // Where everything in the part is, for a history that begins here.
    void RecordStanding(std::uint16_t part);

private:
    // Its entity has gone, or it has ended: no flow runs on.
    [[nodiscard]] bool IsOver() const;

    // Parts and their states.
    void ChangeState(std::uint16_t part, std::uint16_t state, PersistableRef instigator);
    void ForgetAnswers(const LogicPartRun& part, const CompiledLogicState& state);
    void EndPart(std::uint16_t part);
    void LeaveStates();
    [[nodiscard]] bool TakeExit(std::uint16_t part);
    // The event that lets it out, if it is one; none when its conditions do.
    [[nodiscard]] bool LetsOut(std::uint16_t part, std::uint16_t exit, PersistableRef& instigator);
    void TakePutOffChange(std::uint16_t part);

    // Flows.
    void Begin(const LogicFlow& flow);
    // One that begins at the step `start` of the state `part` is in.
    void BeginAt(std::uint16_t start, std::uint16_t part, PersistableRef instigator);
    void RunReady();
    void Advance(std::uint16_t flow);
    LogicFlowOutcome RunSteps(std::uint16_t flow);
    void KeepWritten();
    void RecordRan(std::uint16_t flow);
    // `step`, which the flow was at, is over and leads to `next`.
    void GoOn(std::uint16_t flow, std::uint16_t step, std::uint16_t next);
    void StopPart(std::uint16_t part, LogicFlowStopped why);
    // The step the flow stayed at is over, and it goes on by `exit`.
    void LeaveStep(std::uint16_t flow, std::uint16_t exit);
    void GoTo(std::uint16_t flow, std::uint16_t state);
    void EndFlow(std::uint16_t flow);
    // Marks what it holds, and what the flows and graphs it started hold; whoever cancels then lets go.
    void Cancel(std::uint16_t flow, LogicFlowStopped why);
    void CancelFlowsOf(std::uint16_t part, LogicFlowStopped why);

    // Steps that need their flow kept.
    void Keep(std::uint16_t flow, std::uint16_t step);
    void Hold(std::uint16_t flow, std::uint16_t step);
    void BeginToWait(std::uint16_t flow);
    void RunGraph(std::uint16_t flow);
    void Join(std::uint16_t flow);
    void JoinList(std::uint16_t flow, const CompiledLogicJoin& join);
    [[nodiscard]] bool StartNextInList(std::uint16_t flow, const CompiledLogicJoin& join);
    void StartBranch(std::uint16_t flow, std::uint16_t branch, std::uint16_t instance);
    void BranchEnded(std::uint16_t flow, std::uint16_t branch);

    // What wakes them.
    void HearEvents();
    void Hear(const LogicHeardEvent& heard);
    void WakeWaiting(const LogicHeardEvent& heard);
    // Whether `heard` is the event `listens` is for, on its terms. `listener` is what the history says turned it away.
    [[nodiscard]] bool Takes(const CompiledHeardEvent& listens, const LogicHeardEvent& heard, LogicPlace place,
                             LogicGraphRecord listener);
    void BeginStarts(std::uint16_t part, const LogicHeardEvent& heard);
    void BeginStart(std::uint16_t part, std::uint16_t step, const LogicHeardEvent& heard);
    void GoOnFromWaits();
    // The exit a wait takes now, when it is over.
    [[nodiscard]] std::optional<std::uint16_t> ExitOf(const LogicFlow& flow, const CompiledLogicWait& wait);
    [[nodiscard]] std::uint64_t TicksOf(const CompiledLogicWait& wait, LogicPlace place);

    [[nodiscard]] LogicPlace PlaceOf(const LogicFlow& flow) const;
    [[nodiscard]] LogicPlace PlaceOf(const LogicPartRun& part) const;
    [[nodiscard]] std::uint16_t FlowBegunAt(std::uint16_t part, std::uint16_t step) const;
    [[nodiscard]] static LogicGraphRecord DoneBy(const LogicPartRun& part, LogicGraphDid did);
    [[nodiscard]] LogicGraphRecord DoneBy(const LogicFlow& flow, LogicGraphDid did) const;
    void Record(LogicGraphRecord record);

    LogicGraphRun& Run;
    const LogicGraphHost& Host;
    LogicGraphScratch& Scratch;
    LogicGraphHolding Holding;
    LogicGraphHearing Hearing;
    std::size_t Steps = 0;
    // The event being acted on, when it is one.
    std::uint64_t Acting = kNoLogicEvent;
};
