#include "authoring/AnatomySidesProperty.h"

#include "authoring/AnatomyAuthoring.h"

#include "properties/SettingProperties.h"

#include <optional>
#include <string>

PropertyNode AnatomySidesProperty(const AnatomyAuthoring& body)
{
    return ToggleProperty(std::string(kAnatomyMirror), "Mirror", body.Sides == AnatomySides::Both,
                          "What you do to one side happens to the other.");
}

PropertyEditResult SetAnatomySides(AnatomyAuthoring& body, std::string_view value)
{
    const std::optional<bool> on = ParseToggle(value);
    if (!on)
        return PropertyEditResult::Refused;
    body.Sides = *on ? AnatomySides::Both : AnatomySides::One;
    return PropertyEditResult::Applied;
}
