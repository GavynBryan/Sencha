#pragma once

#include <abilities/AbilitySystem.h>

class LocalCollisionSets;

// What the engine gives AbilityHost::FindHeldPoint: HeldPointFromOwner (zone/OwnedRay.h), which the abilities do not know.
// `sets` outlives it.
[[nodiscard]] AbilityHeldPointFn FindHeldPointsPastOpenings(const LocalCollisionSets* sets);
