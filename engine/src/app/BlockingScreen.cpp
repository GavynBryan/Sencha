#include <app/BlockingScreen.h>

#include <app/Engine.h>
#ifdef SENCHA_ENABLE_UI
#include <app/PauseMenu.h>
#endif

#include <utility>

void BlockingScreen::Hold(Engine& owner, std::string_view name, PauseRequest pause)
{
    if (IsHeld())
        return;
#ifdef SENCHA_ENABLE_UI
    if (PauseMenu* menu = owner.TryPauseMenu(); menu != nullptr && menu->IsOpen())
        menu->Close();
#endif
    BackPressed = false;
    Back = owner.Back().AddConsumer(name, BackPriority::Shell, [this] {
        BackPressed = true;
        return true;
    });
    Paused = owner.Pause().Hold(pause);
}

bool BlockingScreen::Show(Engine& owner, std::string_view name, const UiScreenDesc& desc, UiStackOrder order)
{
#ifdef SENCHA_ENABLE_UI
    return View.OpenOverWindow(owner.TryUi(), name, desc, UiSurfaceInputPolicy::Full, order);
#else
    (void)owner;
    (void)name;
    (void)desc;
    (void)order;
    return false;
#endif
}

void BlockingScreen::Close()
{
    View.Close();
    Back.Reset();
    Paused.Reset();
    BackPressed = false;
}

bool BlockingScreen::TakeBack()
{
    return std::exchange(BackPressed, false);
}
