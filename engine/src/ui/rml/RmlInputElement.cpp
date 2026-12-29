#include "RmlInputElement.h"

#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/Factory.h>

#include <utility>

void RmlInputElement::Register()
{
    static Rml::ElementInstancerGeneric<RmlInputElement> instancer;
    Rml::Factory::RegisterElementInstancer("input", &instancer);
}

void RmlInputElement::OnUpdate()
{
    ElementFormControlInput::OnUpdate();

    // Until its first layout it counts as visible, though a `data-if` may be about to hide it.
    const bool isLaidOut = GetBox().GetSize().x > 0.0f;
    const bool wasShown = std::exchange(IsShown, isLaidOut && IsVisible(true));
    if (wasShown && !IsShown)
        Blur();
    else if (IsShown && !wasShown && HasAttribute("autofocus") && Focus(true))
        Select();
}
