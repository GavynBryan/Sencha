#pragma once

#include <core/json/JsonValue.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// What a decision profile's map is made of: a state, a way out of one, or a way out that every state has. `data` is
// the profile's, with all it inherits.

struct DecisionPart
{
    // None for what every state has.
    std::optional<std::size_t> State;
    // None for the state itself, or for the whole of what every state has.
    std::optional<std::size_t> Exit;

    bool operator==(const DecisionPart&) const = default;
};

// None without one in `data`.
[[nodiscard]] const JsonValue* FindDecisionPart(const JsonValue& data, const DecisionPart& part);
// "$.data.states[1].exits[0]", or "$.data.from_any_state[0]": where problems say it is, and what the map calls it.
[[nodiscard]] std::string DecisionPartPath(const DecisionPart& part);
// The same with its state by name, "$.data.states{fight}.exits[0]", as the sheet of a profile that inherits has it.
[[nodiscard]] std::string DecisionPartPathByName(const JsonValue& data, const DecisionPart& part);

struct DecisionPartAt
{
    DecisionPart Part;
    // What the path goes on with inside it, such as ".when[0]".
    std::string_view Rest;
};
// The part `path` is at or in, whichever way it tells its state. None for a path to anything else.
[[nodiscard]] std::optional<DecisionPartAt> FindDecisionPartAt(const JsonValue& data, std::string_view path);

// The part of `now` that was `part` in `before`, whether it was moved, renamed or changed. None once it is gone.
[[nodiscard]] std::optional<DecisionPart> FollowDecisionPart(const JsonValue& before, const JsonValue& now,
                                                             const DecisionPart& part);

// The state it starts in, or that an exit leads to, by the name written there; none for one there is not.
[[nodiscard]] std::optional<std::size_t> DecisionStateStartedIn(const JsonValue& data);
[[nodiscard]] std::optional<std::size_t> DecisionStateLedTo(const JsonValue& data, const JsonValue& exit);

// "fight", "To fight" or "From any state".
[[nodiscard]] std::string DecisionPartTitle(const JsonValue& data, const DecisionPart& part);
