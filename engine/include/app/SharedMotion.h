#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <net/NetReplicationComponents.h>
#include <physics/components/RigidBody.h>
#include <spline/SplineFollower.h>

#include <vector>

class Logger;
class World;

// On a host, sends the clients every dynamic body but debris (docs/physics/rigid-bodies.md, "Bodies on a client") and
// whatever follows a spline. They have to know what it is: the level authored it, or it is the root of a prefab.
class SharedMotion
{
public:
    // Before each snapshot, outside any query.
    void Share(World& world, Logger& log);

private:
    void FindUnshared(World& world);

    CachedQuery<Query<Read<RigidBody>, Without<NetReplicated>>> Bodies;
    CachedQuery<Query<Read<SplineFollower>, Without<NetReplicated>>> Followers;
    std::vector<EntityId> Found; // kept so that finding none allocates nothing
    std::vector<EntityId> Told;  // those no client can know, which the log has named
};
