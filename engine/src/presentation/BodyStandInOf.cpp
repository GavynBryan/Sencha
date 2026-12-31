#include <presentation/BodyStandInOf.h>

#include <ecs/World.h>
#include <presentation/BodyStandIn.h>

EntityId BodyStandInOf(const World& world, EntityId body)
{
    const BodyStandIn* standIn = world.IsRegistered<BodyStandIn>() ? world.TryGet<BodyStandIn>(body) : nullptr;
    return standIn != nullptr && world.IsAlive(standIn->Entity) ? standIn->Entity : EntityId{};
}
