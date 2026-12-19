#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

class InputContextSet;
class RuntimeFrameLoop;
struct EngineConsoleConfig;

enum class PauseSource : std::uint8_t
{
    // The pause menu.
    Shell,
    // The debug overlay.
    Diagnostics,
    Count,
};

// Each asks for everything the one before it does.
enum class PauseRequest : std::uint8_t
{
    None,
    // Gameplay input goes quiet and the world keeps running.
    InputOnly,
    // The world stops too, unless other machines share it.
    SuspendSimulation,
};

// Whether the game is paused, worked out from what each source asks for
// (docs/gameplay/pause.md).
class PauseState
{
public:
    // Replaces what `source` asked for before, and stands until it asks again.
    void Request(PauseSource source, PauseRequest request);

    // True while this process hosts or has joined a network session.
    void SetSessionLive(bool live) { SessionLive = live; }

    // Whether any source asks for a pause. Input and the simulation follow at the
    // next Apply.
    [[nodiscard]] bool IsPaused() const;
    [[nodiscard]] bool SuspendsSimulation() const;
    [[nodiscard]] bool SuppressesPointerCapture() const { return IsPaused(); }

    // Makes the contexts and the simulation match the requests. `contexts` is
    // null in a world that has no input mapping.
    void Apply(RuntimeFrameLoop& runtime, InputContextSet* contexts);

private:
    std::array<PauseRequest, static_cast<std::size_t>(PauseSource::Count)> Requests{};
    bool SessionLive = false;
    // So that Apply never lifts a suspension somebody else made.
    bool SuspendedSimulation = false;
};

// What the debug overlay asks for. `takesInput` is whether it is open.
[[nodiscard]] PauseRequest DebugOverlayPauseRequest(bool takesInput, const EngineConsoleConfig& console);
