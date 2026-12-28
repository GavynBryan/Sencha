#pragma once

#include "LogicGraphMemory.h"

#include <logic/graph/LogicGraphRun.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

// Whether `asks` says yes of an event that would bring `run` on if it happened now. It is given each of them, and
// where in the table that is listened for, up to the first yes: one that never says so is given them all.
template<typename Asks>
[[nodiscard]] bool AnyEventHeardNow(const LogicGraphRun& run, Asks&& asks)
{
    const auto isRunning = [&](std::size_t part, std::uint16_t start) {
        return std::ranges::any_of(run.Flows, [&](const LogicFlow& flow) {
            return flow.Is != LogicFlow::Status::Free && flow.Part == part && flow.Began == start;
        });
    };
    const auto isHeard = [&](const CompiledHeardEvent& heard, LogicPlace place) {
        return heard.Event.IsValid() && asks(heard, place);
    };
    for (std::size_t part = 0; part < run.Parts.size(); ++part)
    {
        if (run.Parts[part].Is != LogicPartRun::Status::Running)
            continue;
        const CompiledLogicState& state = run.StateOf(run.Parts[part]);
        const LogicPlace place{ .Frame = run.PartOf(run.Parts[part]).Frame, .Instance = run.Parts[part].Instance };
        for (const CompiledLogicExit& exit : state.Exits)
            if (isHeard(exit.Heard, place))
                return true;
        for (std::uint16_t at = state.FirstStep; at < state.FirstHold; ++at)
        {
            const CompiledLogicStep& step = run.StepOf(at);
            if (step.Kind->Part != LogicStepPart::Start)
                continue;
            const CompiledLogicStart& start = LogicBodyOf<CompiledLogicStart>(step);
            if ((start.Restarts || !isRunning(part, at)) && isHeard(start.Heard, place))
                return true;
        }
    }
    return std::ranges::any_of(run.Flows, [&](const LogicFlow& flow) {
        if (flow.Is != LogicFlow::Status::Waiting)
            return false;
        const CompiledLogicStep& step = run.StepOf(flow.At);
        return isHeard(LogicBodyOf<CompiledLogicWait>(step).Heard, { .Frame = step.Frame, .Instance = flow.Instance });
    });
}
