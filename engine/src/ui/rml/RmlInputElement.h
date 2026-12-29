#pragma once

#include <RmlUi/Core/Elements/ElementFormControlInput.h>

// `<input>`, and with `autofocus` it takes the keyboard each time it comes into view, not only when its document
// opens. What it holds is selected, so typing replaces it.
class RmlInputElement final : public Rml::ElementFormControlInput
{
public:
    using Rml::ElementFormControlInput::ElementFormControlInput;

    static void Register();

protected:
    void OnUpdate() override;

private:
    bool InView = false;
};
