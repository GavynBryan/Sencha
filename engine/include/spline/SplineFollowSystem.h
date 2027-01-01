#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <spline/SplineFollower.h>

#include <vector>

class AuthoredEventDispatcher;
struct FixedLogicContext;

// Moves every SplineFollower this machine simulates, before the physics step carries what stands on it.
class SplineFollowSystem
{
public:
    // `events`, which may be null, hears spline.arrived.
    explicit SplineFollowSystem(AuthoredEventDispatcher* events = nullptr)
        : Events(events)
    {
    }

    void FixedLogic(FixedLogicContext& ctx);

private:
    AuthoredEventDispatcher* Events;
    CachedQuery<Query<Read<SplineFollower>>> Followers;
    std::vector<EntityId> Found; // placing one is not for inside a query
};
