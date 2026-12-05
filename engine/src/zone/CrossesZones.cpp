#include <zone/CrossesZones.h>

#include <ecs/World.h>
#include <zone/ZoneHunt.h>

bool MayCrossZones(const World& world, EntityId entity)
{
    return (world.IsRegistered<CrossesZones>() && world.HasComponent<CrossesZones>(entity))
        || (world.IsRegistered<ZoneHunt>() && world.HasComponent<ZoneHunt>(entity));
}
