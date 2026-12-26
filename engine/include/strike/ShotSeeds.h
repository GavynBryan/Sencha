#pragma once

#include <ecs/EntityId.h>

#include <cstdint>
#include <unordered_map>

class World;

// The shots each instigator has fired this tick, a World resource, so a launch
// and a trace in one tick scatter differently.
struct ShotSeeds
{
    std::uint64_t Tick = 0;
    std::unordered_map<EntityId, std::uint32_t, EntityIdHash> ThisTick;
};

// The scatter seed for `instigator`'s next shot on `tick`: from who fired, when,
// and which of that instigator's shots this tick it is, so no other instigator's
// shots change it. Each call counts one shot.
[[nodiscard]] std::uint64_t NextShotSeed(World& world, EntityId instigator, std::uint64_t tick);
