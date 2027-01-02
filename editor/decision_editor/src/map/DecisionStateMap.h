#pragma once

#include "decision/DecisionMoment.h"
#include "map/BoxMap.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <span>
#include <string>

struct DecisionMapSource
{
    // The profile's data, with all it inherits.
    const JsonValue& Data;
    const AuthoringNames& Names;
    std::span<const DataValidationError> Problems{};
    // Paths of what is selected (DecisionParts.h).
    std::span<const std::string> Selected{};
};

// A profile's states, with what an agent may do in each, and its exits from one to another, however unfinished. What
// every state has leaves a box of its own.
[[nodiscard]] BoxMap MapDecisionStates(const DecisionMapSource& profile);

// Marks where an agent is in `moment`, what it goes on to and the exit it takes there.
void MarkDecisionMoment(BoxMap& map, const DecisionMoment& moment);
