#pragma once

#include <app/BackRouter.h>
#include <app/PauseState.h>
#include <ui/UiScreenDesc.h>
#include <ui/UiStandaloneScreen.h>
#include <ui/UiSurface.h>

#include <string_view>

class Engine;

// A screen the player cannot back out of, which keeps the game paused while it
// holds it (docs/gameplay/pause.md, "A screen that holds the game").
class BlockingScreen
{
public:
    BlockingScreen() = default;
    BlockingScreen(const BlockingScreen&) = delete;
    BlockingScreen& operator=(const BlockingScreen&) = delete;

    // Pauses as `pause` asks and takes Back ahead of game UI and the pause
    // menu, which it closes. Holding again changes nothing.
    void Hold(Engine& owner, std::string_view name, PauseRequest pause = PauseRequest::SuspendSimulation);
    // Opens the screen over the window. False where there is no UI.
    bool Show(Engine& owner, std::string_view name, const UiScreenDesc& desc, UiStackOrder order);
    // Closes the screen and lets the game go; it resumes at the next frame's start.
    void Close();

    [[nodiscard]] bool IsHeld() const { return Paused.IsValid(); }
    // Whether Back was pressed since the last call.
    [[nodiscard]] bool TakeBack();
    [[nodiscard]] UiStandaloneScreen& Screen() { return View; }
    [[nodiscard]] const UiStandaloneScreen& Screen() const { return View; }

private:
    UiStandaloneScreen View;
    BackConsumerLease Back;
    PauseHoldLease Paused;
    bool BackPressed = false;
};
