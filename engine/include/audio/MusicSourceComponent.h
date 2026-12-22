#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/MusicTrack.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/ComponentTypeId.h>
#include <world/ComponentAssetOwnership.h>

// Wants a track for as long as it is there and its zone is heard. Docs: docs/audio/music.md.
struct SENCHA_COMPONENT("MusicSource")
       SENCHA_SCHEMA("MusicSource")
       SENCHA_SCENE_CHUNK("MUSC")
MusicSourceComponent
{
    SENCHA_FIELD("track")
    SENCHA_DATA_ASSET(kMusicTrackType)
    SENCHA_LABEL("Track")
    SENCHA_TOOLTIP("The music of this place. It plays the same wherever this entity is.")
    DataAssetHandle Track{};

    SENCHA_FIELD("priority")
    SENCHA_LABEL("Priority")
    SENCHA_TOOLTIP("The highest wins. Of two alike, the one already playing goes on.")
    int Priority = 0;
};

#if !defined(SENCHA_CODEGEN)
#  include <audio/MusicSourceComponent.sencha.h>
#endif

template <>
struct ComponentTraits<MusicSourceComponent> : SchemaAssetOwnership<MusicSourceComponent>
{
};
