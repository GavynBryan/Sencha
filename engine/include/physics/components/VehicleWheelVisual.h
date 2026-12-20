#pragma once

#include <ecs/ComponentAnnotations.h>

#include <cstdint>

// Puts a direct child of a vehicle where one of its wheels is: docs/physics/vehicles.md, "Drawing the wheels".
struct SENCHA_COMPONENT("sencha.physics.vehicle_wheel_visual")
       SENCHA_SCHEMA("VehicleWheelVisual")
       SENCHA_SCENE_CHUNK("VWHL")
VehicleWheelVisual
{
    SENCHA_FIELD("wheel")
    SENCHA_LABEL("Wheel")
    SENCHA_TOOLTIP("Which of its parent vehicle's wheels this moves with, numbered from 0: front axle to rear, left before right. A tracked vehicle's left track comes first. Its own position and rotation are overwritten.")
    std::uint32_t Wheel = 0;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/VehicleWheelVisual.sencha.h>
#endif
