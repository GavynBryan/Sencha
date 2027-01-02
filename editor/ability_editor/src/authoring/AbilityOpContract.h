#pragma once

#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <optional>
#include <string>
#include <string_view>

class VocabularyCatalog;

// What an op is given: a value for each of these fields, and what each can be read from.
struct AbilityOpContract
{
    DataFieldSchema Fields;
    AuthoringNames Names;
    // The member of the op that holds the values, or empty where the op itself does.
    std::string_view Under;
    // What to know of it as it is now: how a cue with no place is given, why a set can be given nothing yet.
    struct Note
    {
        std::string Label;
        std::string Text;
    };
    std::optional<Note> Now;
};

// The arguments the catalog declares for the verb, lease or query `op` runs, the place of a cue, or what a set writes.
// `ability` is the data `op` is in. None for any other op, and for one that runs what nothing declares.
[[nodiscard]] std::optional<AbilityOpContract> AbilityOpContractOf(const JsonValue& ability, const JsonValue& op,
                                                                   const VocabularyCatalog& names);
