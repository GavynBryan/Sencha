#pragma once

#include <RmlUi/Core/Elements/ElementFormControlInput.h>

// `<input>`, which gives the keyboard up when it stops being shown, and with `autofocus` takes it each time it is
// shown, not only when its document opens. What it holds is then selected, so typing replaces it.
class RmlInputElement final : public Rml::ElementFormControlInput
{
public:
    using Rml::ElementFormControlInput::ElementFormControlInput;

    static void Register();

protected:
    void OnUpdate() override;

private:
    bool IsShown = false;
};
