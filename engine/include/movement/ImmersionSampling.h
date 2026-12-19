#pragma once

#include <ecs/EntityId.h>

#include <vector>

class CharacterMoverPool;
class PhysicsQueries;
class PhysicsStepSystem;
class World;
struct FixedLogicContext;
struct Immersion;

// How deep a character stands in fluid where it is now.
[[nodiscard]] Immersion ImmersionOf(const World& world, const PhysicsQueries& queries, EntityId entity);

// Brings a character's Immersion up to date; without movers it is in no fluid. Does nothing for
// a character that carries none. The live tick, replay and a dilated step all call it before the
// step reads it, so a step knows the fluid where it starts from.
void SampleImmersion(World& world, const CharacterMoverPool* movers, EntityId entity);

// SampleImmersion for every character that carries Immersion, at the head of the tick.
class ImmersionSystem
{
public:
    explicit ImmersionSystem(PhysicsStepSystem* physics)
        : Physics(physics)
    {
    }

    void FixedLogic(FixedLogicContext& ctx);

private:
    PhysicsStepSystem* Physics;
    std::vector<EntityId> Carriers;
};
