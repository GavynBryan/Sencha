#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/AudioVoice.h>
#include <audio/SoundDefinition.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/EntityId.h>
#include <world/ComponentAssetOwnership.h>

//=============================================================================
// AudioSourceComponent (docs/audio/runtime.md)
//
// A scene-resident audio emitter: ambient loops and placed one-shots,
// authored in scene JSON and streamed with the zone. This is the emitter;
// SoundPlayer plays what it names.
//
// The authored fields are the schema; the runtime fields (Voice, Started)
// default-initialize on load and are driven by AudioSystem.
//=============================================================================
struct SENCHA_COMPONENT("AudioSource")
       SENCHA_SCHEMA("AudioSource")
       SENCHA_SCENE_CHUNK("ASRC")
AudioSourceComponent
{
    // -- Authored (serialized) -----------------------------------------------
    SENCHA_FIELD("sound")
    SENCHA_DATA_ASSET(kSoundDefinitionType)
    SENCHA_LABEL("Sound")
    SENCHA_TOOLTIP("The sound it plays. One with a falloff comes from where this entity is.")
    DataAssetHandle Sound{};

    SENCHA_FIELD("gain")
    SENCHA_LABEL("Gain")
    SENCHA_TOOLTIP("Multiplies the sound's own gain, for this one placement.")
    float Gain = 1.0f;          // [0, 1]

    SENCHA_FIELD("looping")
    bool Looping = false;

    SENCHA_FIELD("play_on_active")
    bool PlayOnActive = true;   // emit while the zone is audio-active

    // -- Runtime (not serialized) --------------------------------------------
    // The voice this source currently drives. Generational, so a stale id
    // (the voice was stolen or retired) resolves to nothing and AudioSystem
    // treats the source as not playing.
    VoiceId Voice{};
    // One-shots fire once per component lifetime; loops use Voice validity.
    bool Started = false;
};

#if !defined(SENCHA_CODEGEN)
#  include <audio/AudioSourceComponent.sencha.h>
#endif

// Adding retains the sound and nothing more: deserialization is not
// activation, and the zone may be dormant. AudioSystem starts playback.
//
// OnRemove stops the voice, so a removed source or an unloaded zone goes quiet.
template <>
struct ComponentTraits<AudioSourceComponent> : SchemaAssetOwnership<AudioSourceComponent>
{
    static void OnRemove(const AudioSourceComponent& component, World& world, EntityId);
};
