#pragma once

#include "properties/PropertyNode.h"

#include <ui/UiScreenDesc.h>

#include <string_view>
#include <vector>

// The menu under a row's verb: the choices that match what is typed into it, then what is
// typed itself when the verb takes a new name and none of them is it.
[[nodiscard]] std::vector<UiRow> VerbChoiceRows(const PropertyVerb& verb, std::string_view typed);

[[nodiscard]] bool IsTypedInto(const PropertyVerb& verb);
[[nodiscard]] std::string_view TypingHint(const PropertyVerb& verb);
