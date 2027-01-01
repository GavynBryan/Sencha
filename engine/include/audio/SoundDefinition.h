#pragma once

#include <audio/MixState.h>
#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredQuestion.h>
#include <math/DistanceFalloff.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kSoundDefinitionType = "sound.definition";
inline constexpr std::size_t kMaxSoundVariations = 16;

struct SENCHA_RECORD SoundVariation
{
    SENCHA_FIELD("clip") SENCHA_LABEL("Clip") SENCHA_TOOLTIP("The recording. What goes round when it loops.")
    SENCHA_ASSET(Audio)
    std::string Clip;

    SENCHA_FIELD("start") SENCHA_LABEL("Start") SENCHA_TOOLTIP("Heard once first, and runs into the clip.")
    SENCHA_ASSET(Audio) SENCHA_OPTIONAL
    std::string Start{};

    SENCHA_FIELD("end") SENCHA_LABEL("End")
    SENCHA_TOOLTIP("Heard once after the clip, or as soon as a loop is let go. Without one, a loop fades out.")
    SENCHA_ASSET(Audio) SENCHA_OPTIONAL
    std::string End{};

    SENCHA_FIELD("weight") SENCHA_LABEL("Weight")
    SENCHA_TOOLTIP("How often it is picked, next to the others. Two is twice as often as one.")
    SENCHA_MIN(0) SENCHA_OPTIONAL
    float Weight = 1.0f;
};

struct SENCHA_RECORD SoundPitchFollow
{
    // Asked for whatever the sound comes from, or is of. No answer leaves the pitch alone.
    SENCHA_INLINE
    AuthoredQuestion Question{};

    SENCHA_FIELD("from") SENCHA_LABEL("From") SENCHA_TOOLTIP("The answer at which it plays at its own pitch.")
    SENCHA_OPTIONAL
    float From = 0.0f;

    SENCHA_FIELD("to") SENCHA_LABEL("To")
    SENCHA_TOOLTIP("The answer at which its pitch is all the way there. It goes no further past it.") SENCHA_OPTIONAL
    float To = 1.0f;

    SENCHA_FIELD("semitones") SENCHA_LABEL("Semitones")
    SENCHA_TOOLTIP("How much higher it is once all the way there, or lower below zero. Half as much half way.")
    SENCHA_UNITS("semitones") SENCHA_RANGE(-36, 36)
    float Semitones = 0.0f;

    // How far `answer` is from From to To, 0 to 1.
    [[nodiscard]] float ShareAt(float answer) const;
    // Refuses no query, and an end where it starts.
    static std::string Finish(SoundPitchFollow& follow);
};

// How a sound plays: which recordings, how they vary, how far it carries and what gives
// way when there is too much of it. Docs: docs/audio/sound-definitions.md.
struct SENCHA_DATA_TYPE("sound.definition", 1)
       SENCHA_LABEL("Sound")
       SENCHA_DESCRIPTION("How a sound plays: its recordings, how they vary, and how far it carries.")
SoundDefinition
{
    SENCHA_FIELD("variations") SENCHA_LABEL("Variations")
    SENCHA_TOOLTIP("One is picked each time, and not the same one twice running.")
    std::vector<SoundVariation> Variations;

    SENCHA_FIELD("bus") SENCHA_LABEL("Bus") SENCHA_TOOLTIP("The mixer bus it plays on.") SENCHA_OPTIONAL
    std::string Bus = "Sfx";

    SENCHA_FIELD("gain") SENCHA_LABEL("Gain") SENCHA_TOOLTIP("Zero is silent, one is as recorded.")
    SENCHA_RANGE(0, 1) SENCHA_OPTIONAL
    float Gain = 1.0f;

    SENCHA_FIELD("gain_drop") SENCHA_LABEL("Gain drop")
    SENCHA_TOOLTIP("Each time plays up to this much quieter: 0.2 is anywhere from full gain to a fifth less.")
    SENCHA_RANGE(0, 1) SENCHA_OPTIONAL
    float GainDrop = 0.0f;

    SENCHA_FIELD("pitch") SENCHA_LABEL("Pitch") SENCHA_TOOLTIP("Two is an octave up and twice as fast.")
    SENCHA_RANGE(0.125, 8) SENCHA_OPTIONAL
    float Pitch = 1.0f;

    SENCHA_FIELD("pitch_spread") SENCHA_LABEL("Pitch spread")
    SENCHA_TOOLTIP("Each time plays up to this many semitones higher or lower. One or two is enough for footsteps.")
    SENCHA_UNITS("semitones") SENCHA_RANGE(0, 12) SENCHA_OPTIONAL
    float PitchSpreadSemitones = 0.0f;

    SENCHA_FIELD("pitch_follows") SENCHA_LABEL("Pitch follows")
    SENCHA_TOOLTIP("Rises or falls with a number the game answers, such as a speed or a share of health. A loop goes on doing so while held.")
    std::optional<SoundPitchFollow> PitchFollows;

    SENCHA_FIELD("starts_anywhere") SENCHA_LABEL("Starts anywhere")
    SENCHA_TOOLTIP("A loop begins at a random place in its clip, so that several near each other are not in step.")
    SENCHA_OPTIONAL
    bool StartsAnywhere = false;

    SENCHA_FIELD("actor_time") SENCHA_LABEL("Actor time")
    SENCHA_TOOLTIP("Speeds up and slows down with the time of whatever it comes from. At half speed it is an octave lower.")
    SENCHA_OPTIONAL
    bool OnActorTime = false;

    SENCHA_FIELD("falloff") SENCHA_LABEL("Falloff")
    SENCHA_TOOLTIP("How it fades with distance. Without one it is heard the same everywhere, as music and menus are.")
    std::optional<DistanceFalloff> Falloff;

    SENCHA_FIELD("priority") SENCHA_LABEL("Priority")
    SENCHA_TOOLTIP("Higher is kept when too much plays at once.") SENCHA_RANGE(0, 255) SENCHA_OPTIONAL
    std::uint8_t Priority = 0;

    SENCHA_FIELD("most_at_once") SENCHA_LABEL("Most at once")
    SENCHA_TOOLTIP("One more replaces the oldest, one out of reach first, but never a loop. Zero leaves it to the bus.")
    SENCHA_RANGE(0, 64) SENCHA_OPTIONAL
    std::uint32_t MostAtOnce = 0;

    SENCHA_FIELD("shortest_gap") SENCHA_LABEL("Shortest gap")
    SENCHA_TOOLTIP("Asked for again sooner than this, it does not play.") SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float ShortestGapSeconds = 0.0f;

    SENCHA_FIELD("mix_state") SENCHA_LABEL("Mix state")
    SENCHA_TOOLTIP("In force while it plays within reach. For speech, one that makes music and effects quieter.")
    SENCHA_DATA_ASSET(kMixStateType) SENCHA_OPTIONAL
    std::string HeldMixState{};

    // Refuses no variations, too many, or none that could be picked.
    static std::string Finish(SoundDefinition& sound);
};

// What one playing of a sound came out as.
struct SoundTake
{
    std::size_t Variation = 0;
    float Gain = 1.0f;
    float Pitch = 1.0f;
    float LoopBeginsAt = 0.0f; // 0 to 1 of its clip
};

[[nodiscard]] float LowestPitch(const SoundDefinition& sound);

// Advances `seed`. Does not pick `previous` again while another could be picked.
[[nodiscard]] SoundTake DrawSoundTake(const SoundDefinition& sound, std::uint64_t& seed,
                                      std::optional<std::size_t> previous = std::nullopt);

#if !defined(SENCHA_CODEGEN)
#  include <audio/SoundDefinition.sencha.h>
#endif
