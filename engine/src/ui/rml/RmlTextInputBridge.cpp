#include "RmlTextInputBridge.h"

#include <platform/WindowTextInput.h>

#include <RmlUi/Core/TextInputContext.h>
#include <RmlUi/Core/Types.h>

#include <optional>

RmlTextInputBridge::RmlTextInputBridge(SDL_Window* window, WindowTextInput* textInput)
    : TextInput(textInput)
    , Window(window)
{
}

RmlTextInputBridge::~RmlTextInputBridge()
{
    Stop();
}

void RmlTextInputBridge::OnActivate(Rml::TextInputContext* context)
{
    if (context == nullptr)
        return;

    // Tracked whether or not there is a window. Which field has focus is a fact
    // about the UI, and a reader of raw device state gates on it; only the
    // platform call is conditional, because a windowless process has no input
    // method to ask.
    if (Active != nullptr && ActiveOn != Window)
        Stop();
    Active = context;
    ActiveOn = Window;
    if (TextInput == nullptr)
        return;

    // Where the candidate window should sit. An IME that does not know where
    // the caret is puts its candidates over the text being composed, which is
    // the one place they must not be.
    std::optional<SDL_Rect> caret;
    if (Rml::Rectanglef box; context->GetBoundingBox(box))
    {
        caret = SDL_Rect{
            static_cast<int>(box.Left()),
            static_cast<int>(box.Top()),
            static_cast<int>(box.Width()),
            static_cast<int>(box.Height()),
        };
    }
    TextInput->Hold(Window, TextInputHolder::AuthoredUi, caret);
}

void RmlTextInputBridge::OnDeactivate(Rml::TextInputContext* context)
{
    // Only the field that has it may give it up. A deactivation arriving for a
    // field that already lost focus would otherwise stop input for the one that
    // just took it.
    if (context == Active)
        Stop();
}

void RmlTextInputBridge::OnDestroy(Rml::TextInputContext* context)
{
    // A field destroyed while focused -- a screen closing mid-edit, a document
    // reloading under the caret. Without this the platform keeps text input on
    // for a field that no longer exists.
    if (context == Active)
        Stop();
}

void RmlTextInputBridge::Stop()
{
    if (Active == nullptr)
        return;
    Active = nullptr;
    if (TextInput != nullptr)
        TextInput->Release(ActiveOn, TextInputHolder::AuthoredUi);
    ActiveOn = nullptr;
}
