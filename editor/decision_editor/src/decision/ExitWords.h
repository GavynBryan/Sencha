#pragma once

#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>
#include <logic/decision/DecisionState.h>

#include <string>
#include <string_view>

// What must have happened for an exit to be taken: "when rush is done", or "when done" without a `tactic`.
[[nodiscard]] std::string WordsForExitEvent(DecisionExitEvent event, std::string_view tactic);

// When an exit is taken, from what is written: "when rush is done, the agent sees its target".
[[nodiscard]] std::string WordsForExit(const AuthoringNames& names, const JsonValue& exit);
