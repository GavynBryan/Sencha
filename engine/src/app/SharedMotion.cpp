#include <app/SharedMotion.h>

#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <net/NetSpawnPrefab.h>
#include <physics/BodyFollowing.h>
#include <world/identity/PersistableRef.h>
#include <world/identity/PersistentIdMint.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>

namespace
{
// A part of a prefab travels with its root alone, so a client could not tell which part a record means.
bool MakeKnownToClients(World& world, EntityId body)
{
    return HasAuthoredPersistentId(world, body)
        || (world.TryGetIfRegistered<Parent>(body) == nullptr && NameNetSpawnPrefabOf(world, body));
}
} // namespace

void SharedMotion::FindUnshared(World& world)
{
    Found.clear();
    Bodies.In(world).ForEachChunk([&](auto& view) {
        const auto bodies = view.template Read<RigidBody>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (bodies[row].Motion == BodyMotion::Dynamic && !IsDebris(bodies[row]))
                Found.push_back(view.Entity(row));
    });
    if (!world.IsRegistered<SplineFollower>())
        return;
    Followers.In(world).ForEachChunk([&](auto& view) {
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Found.push_back(view.Entity(row));
    });
}

void SharedMotion::Share(World& world, Logger& log)
{
    if (!world.IsRegistered<RigidBody>() || !world.IsRegistered<NetReplicated>())
        return;
    FindUnshared(world);
    std::erase_if(Told, [&](EntityId body) { return !world.IsAlive(body); });
    for (const EntityId body : Found)
    {
        if (MakeKnownToClients(world, body))
            MarkReplicated(world, body);
        else if (std::ranges::find(Told, body) == Told.end())
        {
            Told.push_back(body);
            log.Warn("Entity {} moves on the host alone: no level authored it and it is not the root of a prefab, so "
                     "clients cannot know it",
                     EntityNameForLog(world, body));
        }
    }
}
