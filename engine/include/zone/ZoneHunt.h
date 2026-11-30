#pragma once

#include <ecs/ComponentAnnotations.h>

// Keeps a character hunting while the zones between it and its quarry are not
// loaded: docs/zone/hunting.md. It also lets the character cross zones, as
// CrossesZones does.
struct SENCHA_COMPONENT("sencha.zone_hunt")
       SENCHA_SCHEMA("ZoneHunt")
       SENCHA_SCENE_CHUNK("ZHNT")
ZoneHunt
{
    SENCHA_FIELD("speed")
    SENCHA_LABEL("Speed")
    SENCHA_TOOLTIP("Metres a second it covers from dock to dock through zones that are not loaded.")
    float Speed = 4.0f;
};

#if !defined(SENCHA_CODEGEN)
#  include <zone/ZoneHunt.sencha.h>
#endif
