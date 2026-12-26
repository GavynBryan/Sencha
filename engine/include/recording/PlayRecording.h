#pragma once

#include <core/json/JsonValue.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// What ran in a play session and what it did, as another program reads it:
// docs/gameplay/play-recordings.md.

inline constexpr std::string_view kPlayRecordingType = "play.recording";
inline constexpr int kPlayRecordingVersion = 1;
inline constexpr std::string_view kPlayRecordingExtension = ".playrec";

// One thing that one entity ran.
struct PlayLane
{
    // "logic.graph"
    std::string Kind;
    std::string Entity;
    // What it ran.
    std::string Asset;
    // Tells it from others with the same entity and asset; empty when there are none.
    std::string Label = {};
    // The lane it was run from, and what of that one's asset ran it.
    std::optional<std::uint32_t> Within = {};
    std::string WithinAt = {};
};

// One thing a lane did.
struct PlayRecord
{
    std::uint64_t Tick = 0;
    std::uint32_t Lane = 0;
    // One of its kind's own words, never shown: "entered_state".
    std::string Did;
    // What of its asset did it, as its kind calls that; empty for the whole.
    std::string At = {};
    // In words. Empty when what `More` holds says it all.
    std::string Says = {};
    // What only its kind knows.
    JsonValue::Object More = {};
};
