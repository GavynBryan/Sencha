#pragma once

#include <authored/AuthoredAnnotations.h>

#include <string>

// How something weakens with distance: full strength within Inner, gone beyond Outer.
struct SENCHA_RECORD DistanceFalloff
{
    SENCHA_FIELD("inner") SENCHA_LABEL("Inner") SENCHA_TOOLTIP("Full strength within this.")
    SENCHA_UNITS("m") SENCHA_MIN(0)
    float Inner = 0.0f;

    SENCHA_FIELD("outer") SENCHA_LABEL("Outer") SENCHA_TOOLTIP("Gone beyond this.")
    SENCHA_UNITS("m") SENCHA_MIN(0)
    float Outer = 0.0f;

    // From 1 within Inner to 0 at Outer, in a straight line.
    [[nodiscard]] float StrengthAt(float distance) const;

    // Refuses distances that are not a range.
    static std::string Finish(DistanceFalloff& falloff);

    friend bool operator==(const DistanceFalloff&, const DistanceFalloff&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <math/DistanceFalloff.sencha.h>
#endif
