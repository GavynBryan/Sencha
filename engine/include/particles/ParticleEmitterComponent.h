#pragma once

#include <assets/data/DataAssetHandle.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <math/Vec.h>
#include <particles/ParticleAnchorPolicy.h>
#include <particles/ParticleEffect.h>
#include <world/ComponentAssetOwnership.h>

#include <cstdint>

// A placed particle effect that plays from this entity while the entity is drawn.
// Authored data only: the instance it plays lives in the ParticleRuntime, found by
// entity (docs/gameplay/particles.md, "Placing an effect").
struct SENCHA_COMPONENT("sencha.particle_emitter")
       SENCHA_SCHEMA("ParticleEmitter")
       SENCHA_SCENE_CHUNK("PEMT")
       SENCHA_PLACEABLE("Particle Emitter")
       SENCHA_PLACE_ICON("particles")
ParticleEmitterComponent
{
    SENCHA_FIELD("effect")
    SENCHA_DATA_ASSET(kParticleEffectType)
    SENCHA_LABEL("Effect")
    SENCHA_TOOLTIP("The particle effect it plays.")
    DataAssetHandle Effect{};

    SENCHA_FIELD("active")
    SENCHA_LABEL("Active")
    SENCHA_TOOLTIP("Emits while set. Cleared, it spawns nothing and its particles live out their lifetimes; set "
                   "again, it carries on where it stopped.")
    bool Active = true;

    SENCHA_FIELD("space")
    SENCHA_LABEL("Simulation space")
    SENCHA_TOOLTIP("World leaves particles behind as the entity moves; local keeps them with it. An effect that "
                   "collides plays only in world space.")
    ParticleSimulationSpace Space = ParticleSimulationSpace::World;

    SENCHA_FIELD("when_destroyed")
    SENCHA_LABEL("When destroyed")
    SENCHA_TOOLTIP("What its particles do when the entity is destroyed.")
    ParticleEndPolicy WhenDestroyed = ParticleEndPolicy::Expire;

    SENCHA_FIELD("seed")
    SENCHA_LABEL("Seed")
    SENCHA_TOOLTIP("The same seed spawns the same particles; 0 picks new ones each time it starts.")
    std::uint32_t Seed = 0;

    SENCHA_FIELD("color")
    SENCHA_COLOR
    SENCHA_LABEL("Color")
    SENCHA_TOOLTIP("Multiplies the effect's own colours, those of particles already out too; white leaves them as "
                   "authored.")
    Vec3d Color = Vec3d(1.0f, 1.0f, 1.0f);
};

#if !defined(SENCHA_CODEGEN)
#  include <particles/ParticleEmitterComponent.sencha.h>
#endif

// Owns one reference to its effect, so the effect stays loaded with the entity.
template <>
struct ComponentTraits<ParticleEmitterComponent> : SchemaAssetOwnership<ParticleEmitterComponent>
{
};
