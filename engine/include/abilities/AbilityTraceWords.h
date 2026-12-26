#pragma once

#include <abilities/AbilityTrace.h>
#include <authored/VerbRegistry.h>

#include <functional>
#include <string>
#include <string_view>

class GameplayTagRegistry;
class PlayRecordingWriter;
class World;
struct AbilityDefinition;

// What an ability trace says, in words.

// "Refused", "Ran".
[[nodiscard]] std::string_view AbilityTraceEventLabel(AbilityTraceEvent event);

struct AbilityTraceNames
{
    // The ability's as it is now, which may have loaded anew since the record; null when there is none.
    const AbilityDefinition* Definition = nullptr;
    const GameplayTagRegistry* Tags = nullptr;
    const VerbRegistry* Verbs = nullptr;
    // What the element with a key is called; without it, by its key.
    std::function<std::string(std::string_view key)> Called = {};
};

[[nodiscard]] std::string AbilityPhaseLabel(const AbilityTraceNames& names, std::uint8_t phase);
// The key of the phase, op, condition or transition the record is about; empty for none.
[[nodiscard]] std::string_view AbilityTraceElement(const AbilityTraceRecord& record, const AbilityDefinition* definition);
// What came of it, without its label.
[[nodiscard]] std::string DescribeAbilityTraceRecord(const AbilityTraceRecord& record, const AbilityTraceNames& names);

// The World's trace in a recording of play, a lane for each ability of each actor: docs/gameplay/play-recordings.md.
inline constexpr std::string_view kAbilityLane = "ability";
void WriteAbilityTrace(World& world, PlayRecordingWriter& out);
