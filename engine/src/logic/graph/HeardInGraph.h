#pragma once

#include <logic/graph/CompiledLogicGraph.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <cstdint>

// The event a start or a wait listens for; null for any other step, and for one that did not compile.
[[nodiscard]] inline const CompiledHeardEvent* EventHeardByStep(const CompiledLogicStep& step)
{
    if (step.Body == nullptr)
        return nullptr;
    if (step.Kind->Part == LogicStepPart::Start)
        return &LogicBodyOf<CompiledLogicStart>(step).Heard;
    return step.Kind->Part == LogicStepPart::Wait ? &LogicBodyOf<CompiledLogicWait>(step).Heard : nullptr;
}

// Visits every event that something in `graph` listens for, in whatever state, with the frame it stands in.
template<typename Visit>
void ForEachEventHeardInGraph(const CompiledLogicGraph& graph, Visit&& visit)
{
    for (const CompiledLogicStep& step : graph.Table.Steps)
        if (const CompiledHeardEvent* heard = EventHeardByStep(step); heard != nullptr && heard->Event.IsValid())
            visit(*heard, step.Frame);
    for (const CompiledLogicGraphPart& part : graph.Parts)
        for (const CompiledLogicState& state : part.States)
            for (const CompiledLogicExit& exit : state.Exits)
                if (exit.Heard.Event.IsValid())
                    visit(exit.Heard, part.Frame);
}
