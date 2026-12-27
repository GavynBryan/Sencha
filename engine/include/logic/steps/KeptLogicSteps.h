#pragma once

#include <authored/AuthoredCondition.h>
#include <logic/steps/CompiledLogicSteps.h>
#include <logic/steps/HeardEvent.h>
#include <logic/steps/LogicStepDesc.h>
#include <logic/steps/VerbCall.h>

#include <cstdint>
#include <optional>
#include <vector>

// What whoever keeps a flow is told by a step that needs its flow kept: one form for
// each LogicStepPart, which every kind of that part compiles to.

// LogicStepPart::Start.
struct CompiledLogicStart
{
    // It begins as the state does; otherwise when `Heard` is.
    bool OnEntering = false;
    // Heard again while its flow runs, it begins over; otherwise that is ignored.
    bool Restarts = false;
    CompiledHeardEvent Heard;
};

// LogicStepPart::Hold.
struct CompiledLogicHold
{
    CompiledVerbCall Call;
    // The step whose end lets go; with none it lasts as long as the state.
    std::uint16_t Until = kNoLogicStep;
    // Its place among the table's holds, for the first instance of its frame.
    std::uint16_t First = 0;
};

// A time in seconds is drawn between the two.
struct CompiledWaitTime
{
    CompiledAuthoredValue From;
    CompiledAuthoredValue To;
};

// LogicStepPart::Wait. It waits for the one of these that is there.
struct CompiledLogicWait
{
    std::optional<CompiledWaitTime> Time;
    // Waits when its event is valid.
    CompiledHeardEvent Heard;
    std::vector<std::uint16_t> Until;
    // The step that holds what it waits to have completed.
    std::uint16_t Hold = kNoLogicStep;
    // The exit for a hold that failed; without one it goes on waiting.
    std::optional<std::uint16_t> FailedExit;
};

struct CompiledLogicBranch
{
    // The step's exit that leads to its first step.
    std::uint16_t Starts = 0;
    // The one the step goes on by when this branch is what ended it.
    std::uint16_t Then = 0;
};

// LogicStepPart::Join.
struct CompiledLogicJoin
{
    LogicJoin Join = LogicJoin::All;
    std::vector<CompiledLogicBranch> Branches;
    // Each: the list, the entity it is at, and whether all are worked through at once.
    std::uint16_t List = kNoAuthoredInput;
    std::uint16_t Item = kNoAuthoredInput;
    bool Together = true;
};
