#pragma once

#include "logic/LogicGraphEdits.h"
#include "map/BoxMapPointer.h"

#include <core/json/JsonValue.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

class LogicGraphOutline;

// What a gesture on a graph's map does to the graph. Each that adds something answers its key, for it to be
// selected; none, and `data` is then to be thrown away, when the map cannot do it.

// Puts elements where the map now draws them. False when none of them is one.
[[nodiscard]] bool MoveOnLogicMap(JsonValue& data, std::span<const MapMove::Place> places);
// Lets the map draw these boxes where it would. False when none was put anywhere.
[[nodiscard]] bool ForgetPlacesOnLogicMap(JsonValue& data, std::span<const std::string> boxes);

// An arrow drawn from a box to another: a wire between two steps, or an exit from one state to another.
[[nodiscard]] std::optional<std::string> ConnectOnLogicMap(JsonValue& data, const MapConnect& arrow,
                                                           const LogicGraphOutline& outline);
// An arrow's end put on another box. A wire let go on the ground leads nowhere, and is gone.
[[nodiscard]] bool LeadOnLogicMap(JsonValue& data, const MapReconnect& arrow);

// A state of its own, where one is said, with an exit to it from the state `from` when there is one.
[[nodiscard]] std::optional<std::string> AddStateOnLogicMap(JsonValue& data, std::optional<Vec2d> at,
                                                            const std::optional<std::string>& from,
                                                            const LogicGraphOutline& outline);

// Where a step chosen for the map goes.
struct LogicStepWanted
{
    std::size_t State = 0;
    // The step it follows and by which outlet; neither for one that nothing leads to yet.
    std::optional<LogicGraphElement> After = {};
    std::string Outlet = {};
    std::optional<Vec2d> At = {};
};
[[nodiscard]] std::optional<std::string> AddStepOnLogicMap(JsonValue& data, const LogicStepWanted& wanted,
                                                           std::string_view choice, const LogicGraphOutline& outline);

// One more thing the state holds.
[[nodiscard]] std::optional<std::string> AddHoldOnLogicMap(JsonValue& data, std::size_t state, std::string_view choice,
                                                           const LogicGraphOutline& outline);

// Deletes the boxes and cuts the arrows of these keys. False when there is nothing of them.
[[nodiscard]] bool DeleteOnLogicMap(JsonValue& data, std::span<const std::string> keys);
