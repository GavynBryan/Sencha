#pragma once

#include <ecs/EntityId.h>
#include <ecs/World.h>

#include <vector>

struct BlindHooked
{
    int Value = 0;
};

SENCHA_DECLARE_COMPONENT_TYPE(BlindHooked, "test.lifecycle.blind_hooked");

void AddBlindHookedFromBlindUnit(World& world, EntityId entity, int value);
void RemoveBlindHookedFromBlindUnit(World& world, EntityId entity);
bool ReplaceBlindHookedFromBlindUnit(World& world, EntityId entity, int value);
void AddBlindHookedViaCommandBufferFromBlindUnit(World& world, EntityId entity, int value);
void RemoveBlindHookedViaCommandBufferFromBlindUnit(World& world, EntityId entity);
void AddBlindHookedRunViaCommandBufferFromBlindUnit(
    World& world, const std::vector<EntityId>& entities);
void RemoveBlindHookedRunViaCommandBufferFromBlindUnit(
    World& world, const std::vector<EntityId>& entities);
void InitializeBlindHookedFromBlindUnit(World& world, EntityId entity, int value);
