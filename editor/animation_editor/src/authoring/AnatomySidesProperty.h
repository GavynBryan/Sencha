#pragma once

#include "properties/PropertyNode.h"
#include "properties/PropertySource.h"

#include <string_view>

struct AnatomyAuthoring;

// The switch, on every card of a body, for whether what is done to one side is done to the other.
inline constexpr std::string_view kAnatomyMirror = "mirror";
[[nodiscard]] PropertyNode AnatomySidesProperty(const AnatomyAuthoring& body);
PropertyEditResult SetAnatomySides(AnatomyAuthoring& body, std::string_view value);
