#include <effects/EffectRestoreSystem.h>

#include <app/GameContexts.h>
#include <effects/AppliedEffects.h>
#include <world/SimulationAuthority.h>

void EffectRestoreSystem::FixedLogic(FixedLogicContext& ctx)
{
    if (IsSimulationAuthority(ctx.Entities))
        RestoreAppliedEffects(ctx.Entities, ctx.Time, ctx.Partitions);
}
