#pragma once

#include <app/GameContexts.h>
#include <input/InputAction.h>

class BackRouter;
class PauseState;

// Reads the Back action, offers it to the router, and stops the frame's
// simulation if that paused the game. Runs after the action resolve system
// (docs/gameplay/pause.md, "The frame").
class PauseInputSystem
{
public:
    PauseInputSystem(PauseState& pause, BackRouter& router);

    void PreSimulate(PreSimulateContext& ctx);

private:
    [[nodiscard]] bool BackWasPressed(const World& entities) const;

    PauseState* Pause = nullptr;
    BackRouter* Router = nullptr;
    // The same in every profile: the shell's actions come first in each.
    InputActionId BackAction;
};
