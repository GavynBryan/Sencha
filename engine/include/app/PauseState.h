#pragma once

#include <core/handle/ILifetimeOwner.h>
#include <core/handle/Owned.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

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

struct PauseHoldToken
{
    // Slot index plus one, so a default-constructed token stays invalid.
    std::uint32_t Value = 0;

    friend bool operator==(PauseHoldToken, PauseHoldToken) = default;
};

// Keeps the game paused for as long as it is held, whatever the sources ask.
using PauseHoldLease = Owned<PauseHoldToken>;

// Whether the game is paused, worked out from what each source and each hold
// asks for (docs/gameplay/pause.md).
class PauseState final : public ILifetimeOwner
{
public:
    // Replaces what `source` asked for before, and stands until it asks again.
    void Request(PauseSource source, PauseRequest request);

    // Asks for `request` until the lease is dropped. Nobody else can lift it: a
    // source asking for None, or another hold going, leaves it standing.
    [[nodiscard]] PauseHoldLease Hold(PauseRequest request);
    [[nodiscard]] std::size_t HoldCount() const;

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

    void Attach(std::uint64_t token) override;
    void Detach(std::uint64_t token) override;

private:
    [[nodiscard]] bool AnyAsks(PauseRequest atLeast) const;

    std::array<PauseRequest, static_cast<std::size_t>(PauseSource::Count)> Requests{};
    // A released hold's slot reads None and is reused.
    std::vector<PauseRequest> Holds;
    bool SessionLive = false;
    // So that Apply never lifts a suspension somebody else made.
    bool SuspendedSimulation = false;
};

// What the debug overlay asks for. `takesInput` is whether it is open.
[[nodiscard]] PauseRequest DebugOverlayPauseRequest(bool takesInput, const EngineConsoleConfig& console);
