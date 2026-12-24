#pragma once

#include <ecs/ComponentAnnotations.h>
#include <gameplay_tags/GameplayTagId.h>

// Beside a collider that is a sensor: what the sensor reports at all. docs/physics/sensor-overlaps.md.
struct SENCHA_COMPONENT("sencha.sensor_filter")
       SENCHA_SCHEMA("SensorFilter")
       SENCHA_SCENE_CHUNK("SFLT")
SensorFilter
{
    SENCHA_FIELD("only") SENCHA_OPTIONAL
    SENCHA_LABEL("Only")
    SENCHA_TOOLTIP("Only what carries this gameplay tag, or one beneath it, enters, stays in or exits the sensor. "
                   "Something inside that loses it exits. None asks for no tag.")
    GameplayTagId Only{};

    SENCHA_FIELD("except") SENCHA_OPTIONAL
    SENCHA_LABEL("Except")
    SENCHA_TOOLTIP("What carries this gameplay tag, or one beneath it, is not sensed, even if Only names it. "
                   "Something inside that gains it exits.")
    GameplayTagId Except{};
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/SensorFilter.sencha.h>
#endif
