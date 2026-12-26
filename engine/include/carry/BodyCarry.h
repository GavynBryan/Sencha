#pragma once

#include <ecs/ComponentAnnotations.h>
#include <math/MathSchemas.h>
#include <math/Quat.h>
#include <world/identity/PersistableRef.h>

//=============================================================================
// BodyCarry
//
// On a carrier, the body it carries in front of it and how it holds it. Added
// the first time something is taken, and empty while nothing is carried. A
// client is told what is carried and not how. Not Held, which is an inventory's
// record with a slot. See docs/gameplay/carrying.md.
//=============================================================================
struct SENCHA_COMPONENT("sencha.body_carry")
       SENCHA_SCHEMA("BodyCarry")
       SENCHA_SCENE_CHUNK("BCRY")
       SENCHA_SAVED
BodyCarry
{
    SENCHA_FIELD("body") SENCHA_RUNTIME
    PersistableRef Body{};

    // The body's turn from the carrier's heading, kept from when it was taken.
    SENCHA_FIELD("turn") SENCHA_RUNTIME
    Quatf Turn = Quatf::Identity();

    // Metres from the carrier's aim to the near side of the body.
    SENCHA_FIELD("distance") SENCHA_RUNTIME
    float Distance = 0.0f;

    // The spring that holds it: how quick, in hertz, and how damped, where 1 never overshoots.
    SENCHA_FIELD("frequency") SENCHA_RUNTIME
    float Frequency = 0.0f;
    SENCHA_FIELD("damping") SENCHA_RUNTIME
    float Damping = 0.0f;

    // Newtons and newton metres it may pull and turn with.
    SENCHA_FIELD("max_force") SENCHA_RUNTIME
    float MaxForce = 0.0f;
    SENCHA_FIELD("max_torque") SENCHA_RUNTIME
    float MaxTorque = 0.0f;

    // Metres from where it is held that the body may stay before it is let go.
    SENCHA_FIELD("break_distance") SENCHA_RUNTIME
    float BreakDistance = 0.0f;

    friend bool operator==(const BodyCarry&, const BodyCarry&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <carry/BodyCarry.sencha.h>
#  include <carry/BodyCarryWire.h>
#endif
