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

    // One not laid out yet still counts as visible, whatever is about to hide it.
    const bool laidOut = GetBox().GetSize().x > 0.0f;
    const bool wasInView = std::exchange(InView, laidOut && HasAttribute("autofocus") && IsVisible(true));
    if (InView && !wasInView && Focus(true))
        Select();
}
