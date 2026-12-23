#include <world/WorldGravity.h>

#include <ecs/World.h>

#include <cassert>
#include <cmath>

Gravity WorldGravityOf(const World& world)
{
    const WorldGravity* own = world.TryGetResource<WorldGravity>();
    const float strength = own != nullptr ? own->Strength : WorldGravity{}.Strength;
    assert(std::isfinite(strength) && "WorldGravity: the strength must be finite");
    return Gravity{ .Strength = strength };
}
