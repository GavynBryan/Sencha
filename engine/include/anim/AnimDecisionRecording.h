#pragma once

#include <string_view>

class PlayRecordingWriter;
class World;

// What every entity with an AnimDecisionLog decided, in a recording of play: docs/gameplay/play-recordings.md.
// Names, not ids. See docs/gameplay/animation.md.

inline constexpr std::string_view kAnimRigLane = "animation.rig";

void WriteAnimDecisions(World& world, PlayRecordingWriter& out);
