#include <logic/CommandOrder.h>

#include <abilities/AbilitySystem.h>
#include <anim/AnimSelectSystem.h>
#include <app/EngineSchedule.h>
#include <logic/EffectReactionSystem.h>
#include <logic/ResponsesSystem.h>
#include <logic/graph/LogicGraphSystem.h>
#include <movement/LocomotionSystem.h>
#include <navigation/NavAgentSystem.h>
#include <perception/PerceptionSystem.h>
#include <projectile/ProjectileSystem.h>
#include <seat/SeatSystem.h>
#include <time/ActorTimeSystem.h>

void OrderBeforeCommandsAreApplied(SystemOrder& order)
{
    order.BeforeIfPresent<ActorTimeSystem, PerceptionSystem, AbilitySystem, AnimSelectSystem, NavAgentSystem, SeatSystem,
                          LocomotionSystem, ProjectileSystem, EffectReactionSystem>();
}

void OrderAfterCommandsAreRun(SystemOrder& order)
{
    order.AfterIfPresent<ResponsesSystem, LogicGraphSystem>();
}
