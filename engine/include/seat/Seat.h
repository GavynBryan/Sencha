#pragma once

#include <ecs/ComponentAnnotations.h>
#include <math/MathSchemas.h>
#include <math/Vec.h>
#include <world/identity/PersistableRef.h>

// A place to sit, put as a child of the vehicle or chair it is in: docs/gameplay/seats.md. The middle of
// whoever sits is at its origin, facing its forward.
struct SENCHA_COMPONENT("sencha.seat")
       SENCHA_SCHEMA("Seat")
       SENCHA_SCENE_CHUNK("SEAT")
Seat
{
    SENCHA_FIELD("drives")
    SENCHA_LABEL("Drives")
    SENCHA_TOOLTIP("Whoever sits here drives the vehicle the seat is in.")
    bool Drives = false;

    SENCHA_FIELD("exit")
    SENCHA_LABEL("Exit")
    SENCHA_TOOLTIP("Where the one who sits here gets out, in metres from the seat and turned with it. Without room there, it is the nearest side of the vehicle that has some.")
    Vec3d Exit = Vec3d(-1.5f, 0.0f, 0.0f);
};

// On a character while it sits, the seat it is in. The only record of who sits where.
struct SENCHA_COMPONENT("sencha.seat_occupancy")
       SENCHA_SCHEMA("SeatOccupancy")
       SENCHA_SCENE_CHUNK("SOCC")
       SENCHA_SAVED
SeatOccupancy
{
    SENCHA_FIELD("seat") SENCHA_RUNTIME
    PersistableRef Seat{};

    friend bool operator==(const SeatOccupancy&, const SeatOccupancy&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <seat/Seat.sencha.h>
#endif
