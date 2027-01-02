#pragma once

#include <core/metadata/EnumSchema.h>
#include <ecs/ComponentAnnotations.h>
#include <spline/SplineStops.h>
#include <world/identity/PersistableRef.h>

#include <array>
#include <cstdint>

enum class SplineEnd : std::uint8_t
{
    Stop = 0,
    TurnBack = 1,
    StartAgain = 2,
};

template <>
struct EnumSchema<SplineEnd>
{
    static constexpr std::array Values = {
        EnumValue{ SplineEnd::Stop, "stop", {}, "Brakes and stays there." },
        EnumValue{ SplineEnd::TurnBack, "turn_back", "Turn back", "Brakes, and goes back the way it came." },
        EnumValue{ SplineEnd::StartAgain, "start_again", "Start again", "Goes on from the other end at the speed it had. Nobody is carried across." },
    };
};

enum class SplineFacing : std::uint8_t
{
    Own = 0,
    Along = 1,
};

template <>
struct EnumSchema<SplineFacing>
{
    static constexpr std::array Values = {
        EnumValue{ SplineFacing::Own, "own", "Its own", "Turned as it was placed, whichever way the spline goes." },
        EnumValue{ SplineFacing::Along, "along", "Along the spline", "Its front points the way the spline goes, and it banks with the spline's roll." },
    };
};

// Moves its entity along a spline (docs/gameplay/splines.md, "Following one").
struct SENCHA_COMPONENT("sencha.spline_follower")
       SENCHA_SCHEMA("SplineFollower")
       SENCHA_SCENE_CHUNK("SPLF")
       SENCHA_SAVED
SplineFollower
{
    SENCHA_FIELD("spline")
    SENCHA_LABEL("Spline")
    SENCHA_TOOLTIP("What it travels. It is put there when play starts, wherever it stands.")
    PersistableRef Spline{};

    SENCHA_FIELD("speed")
    SENCHA_TOOLTIP("Metres per second once it is under way.")
    float Speed = 2.0f;

    SENCHA_FIELD("acceleration")
    SENCHA_TOOLTIP("Metres per second it gains or loses each second. Zero is at once. Above the world's gravity, one that brakes on its way down leaves its riders in the air.")
    float Acceleration = 3.0f;

    SENCHA_FIELD("at_end")
    SENCHA_LABEL("At an end")
    SENCHA_TOOLTIP("What it does where the spline ends. A closed spline has no end, and it goes round.")
    SplineEnd AtEnd = SplineEnd::TurnBack;

    SENCHA_FIELD("facing")
    SENCHA_TOOLTIP("Which way it is turned.")
    SplineFacing Facing = SplineFacing::Own;

    SENCHA_FIELD("distance")
    SENCHA_TOOLTIP("Metres along the spline where it starts.")
    double Distance = 0.0;

    SENCHA_FIELD("backwards")
    SENCHA_TOOLTIP("Goes from the last point towards the first.")
    bool Backwards = false;

    SENCHA_FIELD("moving")
    SENCHA_TOOLTIP("Off, it brakes and stands still, until it is started or sent to a stop.")
    bool Moving = true;

    // Below zero towards the first point.
    SENCHA_FIELD("current_speed") SENCHA_RUNTIME
    float CurrentSpeed = 0.0f;

    // The stop it was sent to, where it then stays. Empty is none, and it goes its own way.
    SENCHA_FIELD("going_to") SENCHA_RUNTIME
    SplineStopName GoingTo{};

    // Seconds, at the stop it stands at.
    SENCHA_FIELD("wait_left") SENCHA_RUNTIME
    float WaitLeft = 0.0f;

    // Which curve it was last put on (SplineStore::RevisionOf). On another it is placed and not moved there, and zero asks for that.
    std::uint64_t PutOn = 0;
};

#if !defined(SENCHA_CODEGEN)
#  include <spline/SplineFollower.sencha.h>
#endif
