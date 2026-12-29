#pragma once

#include <app/EngineSchedule.h>
#include <movement/MovementRegistration.h>
#include <navigation/NavAgentSystem.h>

// The traversal kinds the engine's own links have.
void InstallNavigationVocabulary(World& world);

// Registers the navigation agent follower as a movement producer. Opt-in, after
// RegisterMovementSystems; `jobs` may be null, which plans inline.
void RegisterNavigationAgents(EngineSchedule& schedule, RuntimeWorld& runtime, JobSystem* jobs,
                              const DataAssetCache* dataAssets, ConsoleRegistry* console);

// For the Order of a game system that issues navigation requests: the follower
// runs after it, so a request made in tick N is planned in tick N.
inline void OrderBeforeNavigation(SystemOrder& order)
{
    order.Before<NavAgentSystem>();
}
