#include <prediction/GroundHistorySystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/LinkTraversalSystem.h>
#include <ecs/World.h>
#include <world/SimulationTimeline.h>

void GroundHistorySystem::Order(SystemOrder& order)
{
    order.AfterIfPresent<LinkTraversalSystem>();
}

void GroundHistorySystem::Physics(PhysicsContext& ctx)
{
    const PredictedSimulation* predicted = ctx.Entities.TryGetResource<PredictedSimulation>();
    if (predicted != nullptr && ctx.Entities.IsAlive(predicted->Entity))
        Kept.Record(ctx.Entities, *Simulation, predicted->Entity,
                    SimulationTickOf(ctx.Entities, predicted->Entity, ctx.Time.TickIndex));
}
