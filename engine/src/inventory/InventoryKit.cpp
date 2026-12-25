#include <inventory/InventoryKit.h>

#include <abilities/AbilitySystem.h>
#include <app/EngineSchedule.h>
#include <ecs/World.h>
#include <effects/EffectLifetimeSystem.h>
#include <inventory/InventorySerializers.h>
#include <inventory/InventorySystem.h>
#include <inventory/ItemCostProvider.h>
#include <world/ComponentRegistrar.h>

void RegisterInventoryComponents(ComponentRegistrar& registrar)
{
    registrar.AddSerializer(MakeItemEntrySerializer());
    registrar.AddSerializer(MakeItemContainerSerializer());
    registrar.AddSerializer(MakeItemPickupSerializer());
    registrar.AddAll<InventoryComponents>();
}

void InstallInventoryVocabulary(World& world)
{
    if (!world.HasResource<ItemRegistry>())
        world.AddResource<ItemRegistry>();
    DeclareItemCostProvider(world);
}

void RegisterInventorySystems(EngineSchedule& schedule)
{
    if (schedule.Has<InventorySystem>())
        return;
    schedule.Register<InventorySystem>();
    schedule.After<InventorySystem, AbilitySystem>();
    // What an item taken away was doing to its wearer ends in the same tick.
    schedule.After<EffectLifetimeSystem, InventorySystem>();
}
