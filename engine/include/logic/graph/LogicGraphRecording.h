#pragma once

#include <logic/graph/LogicGraphHistory.h>

#include <optional>
#include <string_view>

class PlayRecordingWriter;
class World;

// A graph's history in a recording of play: docs/gameplay/play-recordings.md. Each graph a step runs is a lane
// of its own, within the lane it was run from.

inline constexpr std::string_view kLogicGraphLane = "logic.graph";

// PlayRecord::Did of one; and back, none for a word of no record here.
[[nodiscard]] std::string_view LogicGraphDidName(LogicGraphDid did);
[[nodiscard]] std::optional<LogicGraphDid> LogicGraphDidNamed(std::string_view name);

// Members of PlayRecord::More.
namespace LogicGraphRecordMember
{
// Which of each list around it a step ran for, outermost first, counted from none.
inline constexpr std::string_view kEach = "each";
// LogicGraphRecord::Already, and Failed.
inline constexpr std::string_view kAlready = "already";
inline constexpr std::string_view kFailed = "failed";
} // namespace LogicGraphRecordMember

void WriteLogicGraphHistory(const LogicGraphHistory& history, const World& world, const VerbRegistry& verbs,
                            PlayRecordingWriter& out);
