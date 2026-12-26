#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>

// How a scene.spawn ended, announced at the entity it was spawned at.

struct SENCHA_EVENT("scene.spawned")
       SENCHA_LABEL("Scene spawned")
       SENCHA_PHRASE("a scene spawned at {source} is here")
       SENCHA_CATEGORY("Scene")
       SENCHA_DESCRIPTION("A scene spawned at this entity is here now.")
SceneSpawned
{
    SENCHA_FIELD("root")
    SENCHA_LABEL("Root")
    SENCHA_TOOLTIP("The entity at the top of the scene.")
    EntityId Root{};
};

struct SENCHA_EVENT("scene.spawn_failed")
       SENCHA_LABEL("Scene spawn failed")
       SENCHA_PHRASE("a scene cannot be spawned at {source}")
       SENCHA_CATEGORY("Scene")
       SENCHA_DESCRIPTION("A scene spawned at this entity could not be made. The log says why.")
SceneSpawnFailed
{
};

#if !defined(SENCHA_CODEGEN)
#  include <runtime/spawn/SceneSpawnEvents.sencha.h>
#endif
