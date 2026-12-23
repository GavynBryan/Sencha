#include <movement/IntentInWorld.h>

#include <world/GravityFrame.h>

MovementIntent IntentInWorld(const MovementIntent& intent, const GravityFrame& frame)
{
    MovementIntent turned = intent;
    turned.WishDir = FrameToWorld(frame, intent.WishDir);
    return turned;
}

MovementIntent IntentInWorld(const World& world, EntityId entity, const MovementIntent& intent)
{
    return IntentInWorld(intent, GravityFrameOf(world, entity));
}

MovementIntent IntentFromWorld(const World& world, EntityId entity, const MovementIntent& intentInWorld)
{
    MovementIntent turned = intentInWorld;
    turned.WishDir = WorldToFrame(GravityFrameOf(world, entity), intentInWorld.WishDir);
    return turned;
}
