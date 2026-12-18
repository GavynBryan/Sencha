#pragma once

#include <ecs/ComponentAnnotations.h>

// What drives a vehicle, read each tick until it is written again. Held to its range, and zero where
// it is no number.
struct SENCHA_COMPONENT("sencha.physics.vehicle_controls")
       SENCHA_SCHEMA("VehicleControls")
       SENCHA_SCENE_CHUNK("VCTL")
       SENCHA_SAVED
VehicleControls
{
    SENCHA_FIELD("steering")
    SENCHA_TOOLTIP("From -1, full left, to 1, full right.")
    float Steering = 0.0f;

    SENCHA_FIELD("throttle")
    SENCHA_TOOLTIP("From -1, full backward, to 1, full forward. Against the way it rolls, it brakes first.")
    float Throttle = 0.0f;

    SENCHA_FIELD("brake")
    SENCHA_TOOLTIP("From 0 to 1, full.")
    float Brake = 0.0f;

    SENCHA_FIELD("handbrake")
    SENCHA_TOOLTIP("From 0 to 1, full. Set it on a parked vehicle, or it rolls down a slope.")
    float Handbrake = 0.0f;

    friend bool operator==(const VehicleControls&, const VehicleControls&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/VehicleControls.sencha.h>
#endif
