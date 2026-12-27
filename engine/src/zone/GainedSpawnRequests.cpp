#include <zone/GainedSpawnRequests.h>

#include <ecs/World.h>

#include <algorithm>
#include <utility>

void GainedSpawnRequests::Add(GainedSpawnRequest request)
{
    Remove(request.Scope, request.Id);
    Waiting.push_back(std::move(request));
}

void GainedSpawnRequests::Remove(ZoneStateScope scope, PersistentEntityId id)
{
    std::erase_if(Waiting, [&](const GainedSpawnRequest& request) { return request.Scope == scope && request.Id == id; });
}

void GainedSpawnRequests::MarkEnded(ZoneStateScope scope, PersistentEntityId id)
{
    for (GainedSpawnRequest& request : Waiting)
        if (request.Scope == scope && request.Id == id)
            request.Ended = true;
}

void GainedSpawnRequests::ForgetZone(ZoneStateScope scope)
{
    std::erase_if(Waiting, [&](const GainedSpawnRequest& request) { return request.Scope == scope; });
}

bool GainedSpawnRequests::Awaits(ZoneStateScope scope, PersistentEntityId id) const
{
    return std::ranges::any_of(
        Waiting, [&](const GainedSpawnRequest& request) { return request.Scope == scope && request.Id == id; });
}

bool GainedSpawnRequests::AwaitsHolder(PersistentEntityId id) const
{
    return std::ranges::any_of(Waiting, [&](const GainedSpawnRequest& request) { return request.Id == id; });
}

void RequestGainedSpawn(World& world, GainedSpawnRequest request)
{
    GainedSpawnRequests* requests = world.TryGetResource<GainedSpawnRequests>();
    if (requests == nullptr)
        requests = &world.AddResource<GainedSpawnRequests>();
    requests->Add(std::move(request));
}
