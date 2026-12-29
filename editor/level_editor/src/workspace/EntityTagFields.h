#pragma once

#include <core/metadata/RuntimeSchema.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>

#include <functional>
#include <span>

struct IComponentSerializer;
class World;

// One gameplay tag field of a component a scene saves, and what an entity holds there.
struct EntityTagField
{
    EntityId Entity;
    const IComponentSerializer& Component;
    const RuntimeField& Field;
    GameplayTagId Tag;
};

// Every such field of `entities`, one no tag was chosen for included.
void VisitTagFields(const World& world, std::span<const EntityId> entities,
                    const std::function<void(const EntityTagField&)>& visit);
