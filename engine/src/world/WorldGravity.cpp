#include <world/WorldGravity.h>

#include <ecs/World.h>

Gravity GravityOf(const World& world)
{
    const WorldGravity* own = world.TryGetResource<WorldGravity>();
    return Gravity{ .Strength = own != nullptr ? own->Strength : WorldGravity{}.Strength };
}
