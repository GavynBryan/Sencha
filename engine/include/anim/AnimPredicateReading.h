#pragma once

#include <anim/AnimPredicate.h>
#include <ecs/EntityId.h>

#include <cstdint>
#include <span>

class World;
struct AnimBoundRig;

// The entity's facts, one for each slot its rig binds. None where it carries none, as a prop does.
[[nodiscard]] std::span<const std::uint32_t> AnimFactsOf(const World& world, EntityId entity, const AnimBoundRig& rig);

// What a condition of the entity's base layer reads this tick, but for how long its behavior has run.
[[nodiscard]] AnimPredicateInputs AnimPredicateInputsOf(const World& world, EntityId entity,
                                                        std::span<const std::uint32_t> facts, AnimTick now,
                                                        double tickSeconds);
