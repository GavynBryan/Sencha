#include <effects/AttributeResolveSystem.h>

#include <app/GameContexts.h>
#include <effects/EffectSystem.h>
#include <world/SimulationAuthority.h>

void AttributeResolveSystem::FixedLogic(FixedLogicContext& ctx)
{
    // A client keeps the values the authority resolved: it holds none of the effects.
    if (!IsSimulationAuthority(ctx.Entities))
        return;
    ResolveAttributesWithEffects(ctx.Entities, ctx.Partitions);
}
