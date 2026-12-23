#include <movement/IntentInWorld.h>

#include <ecs/World.h>
#include <world/GravityFrame.h>

MovementIntent IntentInWorld(const MovementIntent& intent, const GravityFrame& frame)
{
    if (FallsAsTheWorldDoes(frame))
        return intent;
    MovementIntent turned = intent;
    turned.WishDir = UnitRotationOf(frame).RotateVector(intent.WishDir);
    return turned;
}

MovementIntent IntentInWorld(const World& world, EntityId entity, const MovementIntent& intent)
{
    const GravityFrame* frame = world.TryGetIfRegistered<GravityFrame>(entity);
    return frame != nullptr ? IntentInWorld(intent, *frame) : intent;
}
