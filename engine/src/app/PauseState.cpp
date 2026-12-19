#include <app/PauseState.h>

#include <core/config/ConsoleConfig.h>
#include <input/InputContextSet.h>
#include <runtime/RuntimeFrameLoop.h>

#include <algorithm>

void PauseState::Request(PauseSource source, PauseRequest request)
{
    Requests[static_cast<std::size_t>(source)] = request;
}

bool PauseState::IsPaused() const
{
    return std::ranges::any_of(Requests, [](PauseRequest request) { return request != PauseRequest::None; });
}

bool PauseState::SuspendsSimulation() const
{
    return !SessionLive
        && std::ranges::any_of(Requests,
                               [](PauseRequest request) { return request == PauseRequest::SuspendSimulation; });
}

void PauseState::Apply(RuntimeFrameLoop& runtime, InputContextSet* contexts)
{
    if (contexts != nullptr)
        contexts->SetSuspended(IsPaused());

    const bool suspend = SuspendsSimulation();
    if (suspend == SuspendedSimulation)
        return;
    runtime.SetSimulationSuspended(suspend);
    SuspendedSimulation = suspend;

    // Tells the input mapper to drop what it gathered while no tick read it.
    if (!suspend)
        runtime.MarkTemporalDiscontinuity(TemporalDiscontinuityReason::SimulationPause);
}

PauseRequest DebugOverlayPauseRequest(bool takesInput, const EngineConsoleConfig& console)
{
    if (!takesInput)
        return PauseRequest::None;
    return console.PauseOnOpen ? PauseRequest::SuspendSimulation : PauseRequest::InputOnly;
}
