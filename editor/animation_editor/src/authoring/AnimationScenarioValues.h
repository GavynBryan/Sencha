#pragma once

#include "authoring/AnimationScenario.h"

#include <anim/AnimRequestSchema.h>
#include <anim/AnimTypes.h>

#include <cstdint>
#include <optional>
#include <string_view>

class GameplayTagRegistry;

// A scenario's values as the facts a rig reads them as.

// "a bool", for a sentence.
[[nodiscard]] std::string_view ScenarioValueKindName(const AnimationScenarioValue& value);
// Null when the value cannot be one of `kind`, such as an undeclared tag.
[[nodiscard]] std::optional<std::uint32_t> EncodeScenarioValue(const AnimationScenarioValue& value, AnimFactKind kind,
                                                               const GameplayTagRegistry* tags);
[[nodiscard]] AnimFactKind FactKindOfParameter(AnimRequestParamKind kind);
