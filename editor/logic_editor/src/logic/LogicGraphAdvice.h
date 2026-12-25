#pragma once

#include "logic/LogicGraphCheck.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

#include <vector>

// What a graph that runs may still get wrong: a flow that waits for something which can have happened already,
// where a query would still answer for it (SENCHA_EVENT_ANSWERED_BY).
[[nodiscard]] std::vector<DataValidationError> AdviseOnLogicGraph(const JsonValue& data, const AuthoringNames& names);
