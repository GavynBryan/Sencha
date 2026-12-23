#pragma once

#include <core/metadata/EditorVisual.h>
#include <ecs/ComponentAnnotations.h>

#include <cstdint>

// On a sensor: how it rings and echoes for a listener inside, in place of what was measured there.
// docs/audio/acoustic-volumes.md.
struct SENCHA_COMPONENT("AcousticRoom")
       SENCHA_SCHEMA("AcousticRoom")
       SENCHA_SCENE_CHUNK("ACRM")
AcousticRoom
{
    SENCHA_FIELD("ring_seconds") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How long a loud sound rings on, 0 to 10. A living room 0.4, a hall 2, a cathedral 6.")
    float RingSeconds = 1.5f;

    SENCHA_FIELD("ring_level") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How loud the ringing is against the sound, 0 to 1. At 0 it does not ring.")
    float RingLevel = 0.3f;

    SENCHA_FIELD("ring_highs") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How long high sounds ring, as a share of the rest, 0 to 1. Less is duller.")
    float RingHighShare = 0.5f;

    SENCHA_FIELD("echo_seconds") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How long until one distinct echo. A wall 34 m off gives 0.2.")
    float EchoSeconds = 0.0f;

    SENCHA_FIELD("echo_level") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How loud that echo is against the sound, 0 to 1. At 0 there is none.")
    float EchoLevel = 0.0f;

    SENCHA_FIELD("priority") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Where several overlap the highest counts, and of equals the smallest.")
    std::int32_t Priority = 0;
};

#if !defined(SENCHA_CODEGEN)
#  include <spatial/acoustic/AcousticRoom.sencha.h>
#endif

template <>
struct ComponentEditorVisual<AcousticRoom>
{
    static constexpr std::optional<EditorVisual> Value = EditorVisual{
        .VisualKind = EditorVisual::Kind::VolumeTint,
        .AssetPath = {},
        .Fill = { 0.1f, 0.55f, 0.35f, 0.14f },
        .Edge = { 0.2f, 0.9f, 0.6f, 0.95f },
    };
};
