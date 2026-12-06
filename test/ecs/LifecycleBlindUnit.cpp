// Must not see ComponentTraits<BlindHooked>; an include that brings them in makes the tests pass vacuously.
#include "LifecycleBlindUnit.h"

#include <ecs/CommandBuffer.h>

void AddBlindHookedFromBlindUnit(World& world, EntityId entity, int value)
{
    world.AddComponent<BlindHooked>(entity, BlindHooked{ value });
}

void RemoveBlindHookedFromBlindUnit(World& world, EntityId entity)
{
    world.RemoveComponent<BlindHooked>(entity);
}

bool ReplaceBlindHookedFromBlindUnit(World& world, EntityId entity, int value)
{
    return world.ReplaceComponent<BlindHooked>(entity, BlindHooked{ value });
}

void AddBlindHookedViaCommandBufferFromBlindUnit(World& world, EntityId entity, int value)
{
    CommandBuffer commands(world);
    commands.AddComponent<BlindHooked>(entity, BlindHooked{ value });
    commands.Flush();
}

void RemoveBlindHookedViaCommandBufferFromBlindUnit(World& world, EntityId entity)
{
    CommandBuffer commands(world);
    commands.RemoveComponent<BlindHooked>(entity);
    commands.Flush();
}

void AddBlindHookedRunViaCommandBufferFromBlindUnit(
    World& world, const std::vector<EntityId>& entities)
{
    CommandBuffer commands(world);
    for (std::size_t i = 0; i < entities.size(); ++i)
        commands.AddComponent<BlindHooked>(entities[i], BlindHooked{ static_cast<int>(i) });
    commands.Flush();
}

void RemoveBlindHookedRunViaCommandBufferFromBlindUnit(
    World& world, const std::vector<EntityId>& entities)
{
    CommandBuffer commands(world);
    for (const EntityId entity : entities)
        commands.RemoveComponent<BlindHooked>(entity);
    commands.Flush();
}

void InitializeBlindHookedFromBlindUnit(World& world, EntityId entity, int value)
{
    world.InitializeComponent<BlindHooked>(entity, BlindHooked{ value });
}
