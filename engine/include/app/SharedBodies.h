#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <net/NetReplicationComponents.h>
#include <physics/components/RigidBody.h>

#include <vector>

class Logger;
class World;

// On a host, sends every dynamic body but debris to the clients, who follow it (docs/physics/rigid-bodies.md, "Bodies on a
// client"). They have to know what it is: the level authored it, or it is the root of a prefab.
class SharedBodies
{
public:
    // Before each snapshot, outside any query.
    void Share(World& world, Logger& log);

private:
    CachedQuery<Query<Read<RigidBody>, Without<NetReplicated>>> Unshared;
    std::vector<EntityId> Found; // kept so that finding none allocates nothing
    std::vector<EntityId> Told;  // those no client can know, which the log has named
};
