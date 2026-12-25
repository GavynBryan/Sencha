#pragma once

#include <ecs/ComponentAnnotations.h>
#include <math/Vec.h>

#include <cstdint>

// A box round a room, centred on the entity, whose surfaces reflect a picture of that room. The entity's
// rotation and scale do not turn or stretch it. docs/renderer/reflections.md.
struct SENCHA_COMPONENT("ReflectionVolume")
       SENCHA_SCHEMA("ReflectionVolume")
       SENCHA_SCENE_CHUNK("RFVL")
       SENCHA_PLACEABLE("Reflection Volume")
       SENCHA_PLACE_ICON("reflection")
ReflectionVolumeComponent
{
    SENCHA_FIELD("half_extents")
    SENCHA_TOOLTIP("Metres from the centre to each wall. Fit the box to the room: reflections line up with its sides.")
    Vec3d HalfExtents = Vec3d(4.0f, 2.0f, 4.0f);

    SENCHA_FIELD("capture_offset")
    SENCHA_TOOLTIP("Where the room is pictured from, in metres from the centre. Move it clear of anything standing there.")
    Vec3d CaptureOffset = Vec3d(0.0f, 0.0f, 0.0f);

    SENCHA_FIELD("priority")
    SENCHA_TOOLTIP("Where several overlap the highest counts, and of equals the smallest.")
    std::int32_t Priority = 0;
};

#if !defined(SENCHA_CODEGEN)
#  include <render/ReflectionVolumeComponent.sencha.h>
#endif
