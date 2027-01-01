#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <spline/SplineFollower.h>

#include <vector>

struct FixedLogicContext;

// Moves every SplineFollower this machine simulates, before the physics step carries what stands on it.
class SplineFollowSystem
{
public:
    void FixedLogic(FixedLogicContext& ctx);

private:
    CachedQuery<Query<Read<SplineFollower>>> Followers;
    std::vector<EntityId> Found; // placing one is not for inside a query
};
