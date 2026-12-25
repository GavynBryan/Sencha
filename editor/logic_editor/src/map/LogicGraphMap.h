#pragma once

#include "logic/LogicGraphCheck.h"
#include "map/BoxMap.h"
#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// A graph as boxes and arrows, however unfinished. LogicMapKeys.h says what each is called.

struct LogicMapSource
{
    // The graph's data, with all it inherits.
    const JsonValue& Data;
    const AuthoringNames& Names;
    std::span<const DataValidationError> Problems{};
    std::span<const DataValidationError> Advice{};
    // Keys of what is selected.
    std::span<const std::string> Selected{};
};

// Its states, with what each holds and what begins in it, and the ways from one to another: their exits, and
// the steps that go to a state.
[[nodiscard]] BoxMap MapLogicStates(const LogicMapSource& graph);
// One state's steps and the wires that join them, then what it holds and its exits.
[[nodiscard]] BoxMap MapLogicFlow(const LogicMapSource& graph, std::size_t state);

// Where the map has been told to draw an element, or none.
[[nodiscard]] std::optional<Vec2d> LogicDrawnAt(const JsonValue& element);
// The state the box or arrow `key` leads into; none for one that leads nowhere, or stays in its own.
[[nodiscard]] std::optional<std::size_t> LogicStateLedTo(const JsonValue& data, std::string_view key);
