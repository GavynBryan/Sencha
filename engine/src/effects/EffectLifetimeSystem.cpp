#include <effects/EffectLifetimeSystem.h>

#include <app/GameContexts.h>
#include <effects/EffectSystem.h>
#include <world/SimulationAuthority.h>

void EffectLifetimeSystem::FixedLogic(FixedLogicContext& ctx)
{
    if (!IsSimulationAuthority(ctx.Entities))
        return;
    TickEffects(ctx.Entities, ctx.Partitions);
}
