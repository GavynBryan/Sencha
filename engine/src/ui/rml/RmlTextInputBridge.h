#pragma once

#include <RmlUi/Core/Header.h>
#include <RmlUi/Core/Traits.h>
#include <RmlUi/Core/TextInputHandler.h>

class WindowTextInput;
struct SDL_Window;

//=============================================================================
// RmlTextInputBridge
//
// Turns a focused text field into platform text input, and back again.
//
// This is what makes typing work as typing: the platform reports composed
// characters -- a dead key resolved, an IME candidate committed, an AltGr
// combination -- and a document receives those, rather than a keycode stream
// somebody tried to reassemble into text. Reconstructing characters from keys
// is wrong in every locale that is not the author's.
//
// It also decides when the on-screen keyboard and the IME candidate window
// appear at all, which is why text input is started and stopped rather than
// left on: a platform with text input always active is a platform where the
// IME is always eligible to eat a keystroke meant for the game.
//=============================================================================
class RmlTextInputBridge final : public Rml::TextInputHandler
{
public:
    // The window text input is held on, and who holds it there. Both null in a
    // headless process, which has no input method to talk to.
    RmlTextInputBridge(SDL_Window* window, WindowTextInput* textInput);
    ~RmlTextInputBridge() override;

    void OnActivate(Rml::TextInputContext* context) override;
    void OnDeactivate(Rml::TextInputContext* context) override;
    void OnDestroy(Rml::TextInputContext* context) override;

    // Whether a text field currently has focus. A raw reader of the device
    // snapshot gates on this: the keystrokes being typed into a field are in
    // that snapshot, faithfully, and were not meant for whatever else reads it.
    [[nodiscard]] bool IsTextInputActive() const { return Active != nullptr; }

    // The window a field focused from now on takes text input against: the
    // runtime names the window of the surface it is about to deliver to.
    void SetWindow(SDL_Window* window) { Window = window; }

    // The window the focused field's text input runs on; null when none does.
    [[nodiscard]] SDL_Window* ActiveWindow() const { return Active != nullptr ? ActiveOn : nullptr; }

private:
    void Stop();

    WindowTextInput* TextInput = nullptr;
    SDL_Window* Window = nullptr;
    SDL_Window* ActiveOn = nullptr;
    Rml::TextInputContext* Active = nullptr;
};
