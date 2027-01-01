#include <spline/SplineRegistration.h>

#include <world/relocation/RelocationRules.h>

namespace
{
void NotePlaced(void*, World& world, EntityId entity, const RelocationFrame&)
{
    SplineStoreOf(world).NotePlacedElsewhere(entity);
}
} // namespace

void RegisterSplineRelocation(World& world)
{
    SetRelocationRule<Spline>(world, RelocationRuleKind::Mirrors, &NotePlaced);
}
