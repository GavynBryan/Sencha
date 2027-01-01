#pragma once

#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

class VocabularyCatalog;

// What an ability's ops may give a verb, a lease or a query: its ports, its locals with a hit's fields beside
// them, and its parameters. `data` is the ability's own.
[[nodiscard]] AuthoringNames AbilityAuthoringNames(const JsonValue& data, const VocabularyCatalog& catalog);
// Those of them a cue can be at (CanPlaceAbilityCue), a whole hit among them.
[[nodiscard]] AuthoringNames AbilityCuePlaceNames(const JsonValue& data, const VocabularyCatalog& catalog);
