#include <app/PauseState.h>

#include <core/config/ConsoleConfig.h>
#include <input/InputContextSet.h>
#include <runtime/RuntimeFrameLoop.h>

#include <algorithm>
#include <cstring>

void PauseState::Request(PauseSource source, PauseRequest request)
{
    Requests[static_cast<std::size_t>(source)] = request;
}

PauseHoldLease PauseState::Hold(PauseRequest request)
{
    if (request == PauseRequest::None)
        return {};
    auto free = std::ranges::find(Holds, PauseRequest::None);
    if (free == Holds.end())
        free = Holds.insert(Holds.end(), PauseRequest::None);
    *free = request;
    return PauseHoldLease(this, PauseHoldToken{ static_cast<std::uint32_t>(free - Holds.begin() + 1) });
}

std::size_t PauseState::HoldCount() const
{
    return Holds.size() - static_cast<std::size_t>(std::ranges::count(Holds, PauseRequest::None));
}

bool PauseState::AnyAsks(PauseRequest atLeast) const
{
    const auto asks = [atLeast](PauseRequest request) { return request >= atLeast; };
    return std::ranges::any_of(Requests, asks) || std::ranges::any_of(Holds, asks);
}

bool PauseState::IsPaused() const
{
    return AnyAsks(PauseRequest::InputOnly);
}

bool PauseState::SuspendsSimulation() const
{
    return !SessionLive && AnyAsks(PauseRequest::SuspendSimulation);
}

void PauseState::Attach(std::uint64_t)
{
    // Hold made the slot live; a hold is one holder's, never shared.
}

void PauseState::Detach(std::uint64_t token)
{
    std::uint32_t value = 0;
    std::memcpy(&value, &token, sizeof(value));
    if (value != 0 && value <= Holds.size())
        Holds[value - 1] = PauseRequest::None;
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
