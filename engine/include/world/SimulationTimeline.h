#pragma once

#include <ecs/EntityId.h>

#include <cstdint>

// The entity this process simulates ahead of the authority, named on the command
// timeline its commands are stamped in (docs/gameplay/animation.md, "Timing across
// machines"). The host publishes it beside SimulationAuthority; absent, nothing is predicted.
struct PredictedSimulation
{
    EntityId Entity;
    std::int64_t CommandTickOffset = 0;
};

class World;

[[nodiscard]] bool IsLocallyPredicted(const World& world, EntityId entity);

// Whether this process steps the entity itself, as the authority or ahead of it, rather than showing what
// arrives for it.
[[nodiscard]] bool IsSimulatedHere(const World& world, EntityId entity);

// `localTick` as `entity`'s simulation names it: the command timeline for the
// entity this process predicts, the newest authority tick heard of for any other.
// Floors at zero.
[[nodiscard]] std::uint64_t SimulationTickOf(const World& world, EntityId entity, std::uint64_t localTick);
