#pragma once

#include "rehearsal/RehearsedCalls.h"

#include <core/json/JsonValue.h>
#include <core/metadata/EnumSchema.h>
#include <logic/EntitySlots.h>
#include <logic/graph/LogicGraphDesc.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// In ticks: ten minutes at 60 a second. A rehearsal that comes this far goes no further, and says so.
inline constexpr std::uint64_t kLongestRehearsal = 36'000;

enum class RehearsalActKind : std::uint8_t
{
    Does,
    Answers,
    Gives,
    Refuses,
    Accepts,
    Completes,
    Fails,
};

template <>
struct EnumSchema<RehearsalActKind>
{
    static constexpr std::array Values = {
        EnumValue{ RehearsalActKind::Does, "does", "Does", "The command in `with` is carried out, as in a level." },
        EnumValue{ RehearsalActKind::Answers, "answers", "Answers", "The query answers `with` from now on. Without it, what it answers is not known." },
        EnumValue{ RehearsalActKind::Gives, "gives", "Gives", "The verb answers `with` from now on. Without it, what such a value starts at." },
        EnumValue{ RehearsalActKind::Refuses, "refuses", "Refuses", "The verb refuses for the reason in `with` from now on." },
        EnumValue{ RehearsalActKind::Accepts, "accepts", "Accepts", "The verb no longer refuses." },
        EnumValue{ RehearsalActKind::Completes, "completes", "Completes", "What the verb holds now has done what it was asked: the one numbered `with`, from 1, of those that are the same, or all of them." },
        EnumValue{ RehearsalActKind::Fails, "fails", "Fails", "What the verb holds now cannot do what it was asked: which of it, as for `completes`." },
    };
};

// One thing a person does to a rehearsed graph, before the logic of its tick.
struct RehearsalAct
{
    std::uint64_t Tick = 0;
    RehearsalActKind Kind = RehearsalActKind::Does;
    // The verb or query it is about, and what that is given (RehearsedCall).
    std::string Of = {};
    std::optional<std::string> Given = {};
    JsonValue With = {};

    [[nodiscard]] RehearsedCall Call() const { return { .Name = Of, .Given = Given }; }
};

// Everything a rehearsal follows from: the same script always goes the same way.
struct RehearsalScript
{
    std::string Graph;
    // The game's own, which a wait in seconds is counted by.
    double TickRate = 60.0;
    // How many stand-ins a slot gets, where that is not the usual number.
    std::map<std::string, std::uint32_t, std::less<>> Counts = {};
    // The components each slot's stand-ins have besides the one the slot asks for, for the conditions that ask.
    std::map<std::string, std::vector<std::string>, std::less<>> Components = {};
    // Those of the entity the graph is on.
    std::vector<std::string> OwnComponents = {};
    // The graph's own settings, `[{"key", "value" or "text"}]`; null for none.
    JsonValue Settings = {};
    // By their ticks; those of one tick in the order they are done.
    std::vector<RehearsalAct> Acts = {};
    // The last tick it runs.
    std::uint64_t End = 0;
};

// The label of the entity the graph is on.
inline constexpr std::string_view kRehearsedSelf = "self";

// As many as `script` asks for and the slot takes. Unasked, one for a single entity and two for a list.
[[nodiscard]] std::uint32_t RehearsedCountOf(const LogicSlot& slot, const RehearsalScript& script);

// A script as JSON: {"graph", "tick_rate", "counts", "components", "own_components", "settings", "end",
// "acts": [{"tick", "act", "of", "given", "with"}]}.
[[nodiscard]] JsonValue RehearsalScriptJson(const RehearsalScript& script);
// Reports every problem before answering false.
[[nodiscard]] bool ReadRehearsalScript(const JsonValue& json, RehearsalScript& out, std::vector<std::string>& problems);
