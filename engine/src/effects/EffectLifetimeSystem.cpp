#include <effects/EffectLifetimeSystem.h>

#include <app/GameContexts.h>
#include <effects/AppliedEffects.h>
#include <effects/EffectSystem.h>
#include <world/SimulationAuthority.h>

void EffectLifetimeSystem::FixedLogic(FixedLogicContext& ctx)
{
    if (!IsSimulationAuthority(ctx.Entities))
        return;
    RestoreAppliedEffects(ctx.Entities, ctx.Time, ctx.Partitions);
    TickEffects(ctx.Entities, ctx.Partitions);
}
