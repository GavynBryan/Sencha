#pragma once

#include <authored/AuthoredAnnotations.h>

#include <string>
#include <string_view>

inline constexpr std::string_view kMusicTrackType = "music.track";

// A piece of music: an opening heard once, a loop heard for as long as it is wanted, or one into
// the other. Docs: docs/audio/music.md.
struct SENCHA_DATA_TYPE("music.track", 1)
       SENCHA_LABEL("Music track")
       SENCHA_DESCRIPTION("A piece of music: what is heard once, what goes round after it, and how it fades.")
MusicTrack
{
    SENCHA_FIELD("opening") SENCHA_LABEL("Opening")
    SENCHA_TOOLTIP("Heard once, and runs into the loop with no gap. Without a loop, the track ends with it.")
    SENCHA_ASSET(CompressedAudio) SENCHA_OPTIONAL
    std::string Opening{};

    SENCHA_FIELD("loop") SENCHA_LABEL("Loop") SENCHA_TOOLTIP("Goes round for as long as the track is wanted.")
    SENCHA_ASSET(CompressedAudio) SENCHA_OPTIONAL
    std::string Loop{};

    SENCHA_FIELD("bus") SENCHA_LABEL("Bus")
    SENCHA_TOOLTIP("The mixer bus it plays on. One track fades into another only on a bus with room for two.")
    SENCHA_OPTIONAL
    std::string Bus = "Music";

    SENCHA_FIELD("gain") SENCHA_LABEL("Gain") SENCHA_TOOLTIP("Zero is silent, one is as recorded.")
    SENCHA_RANGE(0, 1) SENCHA_OPTIONAL
    float Gain = 1.0f;

    SENCHA_FIELD("fade_in") SENCHA_LABEL("Fade in")
    SENCHA_TOOLTIP("Zero starts at full volume, as an opening with a first note should.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float FadeInSeconds = 0.0f;

    SENCHA_FIELD("fade_out") SENCHA_LABEL("Fade out")
    SENCHA_TOOLTIP("How long it takes to go once it is not wanted, or another takes over. Zero is at once.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float FadeOutSeconds = 2.0f;

    // Refuses one with neither an opening nor a loop.
    static std::string Finish(MusicTrack& track);
};

#if !defined(SENCHA_CODEGEN)
#  include <audio/MusicTrack.sencha.h>
#endif
