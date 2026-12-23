#pragma once

#include <ecs/ComponentAnnotations.h>

// On an entity with a collider that stands in openings and moves, or may be gone: sound is quieter through what
// the collider covers of one. docs/audio/doors-and-curtains.md.
struct SENCHA_COMPONENT("SoundBlocker")
       SENCHA_SCHEMA("SoundBlocker")
       SENCHA_SCENE_CHUNK("SBLK")
SoundBlocker
{
    SENCHA_FIELD("decibels") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How many decibels quieter sound is through an opening this covers completely, 0 to 120. A curtain "
                   "stops about 5, a wooden door 25, a blast door 60. Left even a little open, it stops far less.")
    float Decibels = 30.0f;
};

#if !defined(SENCHA_CODEGEN)
#  include <spatial/acoustic/SoundBlocker.sencha.h>
#endif
