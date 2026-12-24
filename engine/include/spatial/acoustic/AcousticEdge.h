#pragma once

#include <core/metadata/EditorVisual.h>
#include <ecs/ComponentAnnotations.h>

// On a sensor: sound between what is inside it and what is outside loses this besides what is in its way.
// docs/audio/acoustic-volumes.md.
struct SENCHA_COMPONENT("AcousticEdge")
       SENCHA_SCHEMA("AcousticEdge")
       SENCHA_SCENE_CHUNK("ACED")
AcousticEdge
{
    SENCHA_FIELD("decibels") SENCHA_OPTIONAL
    SENCHA_TOOLTIP("How many decibels quieter sound is between inside and outside, -120 to 120. Below 0 it gives back "
                   "some of what the walls take, and is never louder than with nothing in the way.")
    float Decibels = 12.0f;
};

#if !defined(SENCHA_CODEGEN)
#  include <spatial/acoustic/AcousticEdge.sencha.h>
#endif

template <>
struct ComponentEditorVisual<AcousticEdge>
{
    static constexpr std::optional<EditorVisual> Value = EditorVisual{
        .VisualKind = EditorVisual::Kind::VolumeTint,
        .AssetPath = {},
        .Fill = { 0.45f, 0.5f, 0.05f, 0.14f },
        .Edge = { 0.8f, 0.9f, 0.15f, 0.95f },
    };
};
