#pragma once

#include <audio/LowPass.h>
#include <authored/AuthoredAnnotations.h>

#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kMixStateType = "mix.state";

struct SENCHA_RECORD MixChange
{
    SENCHA_FIELD("bus") SENCHA_LABEL("Bus") SENCHA_TOOLTIP("The bus it changes, and with it those under it.")
    std::string Bus;

    SENCHA_FIELD("gain") SENCHA_LABEL("Gain") SENCHA_TOOLTIP("Multiplies the bus's volume. Zero silences it.")
    SENCHA_RANGE(0, 1) SENCHA_OPTIONAL
    float Gain = 1.0f;

    SENCHA_FIELD("low_pass") SENCHA_LABEL("Low pass")
    SENCHA_TOOLTIP("Cuts what is above this. 800 is about right for under water.")
    SENCHA_UNITS("Hz") SENCHA_RANGE(20, 20000) SENCHA_OPTIONAL
    float LowPassHz = kUnfilteredHz;

    SENCHA_FIELD("waver") SENCHA_LABEL("Waver")
    SENCHA_TOOLTIP("Its pitch drifts slowly this far up and down. A quarter to a half is about right for under water.")
    SENCHA_UNITS("semitones") SENCHA_RANGE(0, 12) SENCHA_OPTIONAL
    float WaverSemitones = 0.0f;
};

// A change to the mix for as long as something holds it. Docs: docs/audio/mix-states.md.
struct SENCHA_DATA_TYPE("mix.state", 1)
       SENCHA_LABEL("Mix state")
       SENCHA_DESCRIPTION("A temporary change to the mix: which buses are quieter, muffled or wavering, and how fast.")
MixState
{
    SENCHA_FIELD("changes") SENCHA_LABEL("Changes") SENCHA_TOOLTIP("What it does, one for each bus.")
    std::vector<MixChange> Changes;

    SENCHA_FIELD("fade_in") SENCHA_LABEL("Fade in") SENCHA_TOOLTIP("Zero is at once.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float FadeInSeconds = 0.25f;

    SENCHA_FIELD("linger") SENCHA_LABEL("Linger")
    SENCHA_TOOLTIP("Stays this long once nothing holds it, then fades out. Covers the pauses in a conversation.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float LingerSeconds = 0.0f;

    SENCHA_FIELD("fade_out") SENCHA_LABEL("Fade out") SENCHA_TOOLTIP("Zero is at once.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float FadeOutSeconds = 1.0f;

    // Refuses no changes, one with no bus, and two for one bus.
    static std::string Finish(MixState& state);
};

#if !defined(SENCHA_CODEGEN)
#  include <audio/MixState.sencha.h>
#endif
