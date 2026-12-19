#pragma once

#include <ecs/EntityId.h>

#include <vector>

class CharacterMoverPool;
class PhysicsStepSystem;
class World;
struct FixedLogicContext;

// Brings a character's Immersion up to date; without movers it is in no fluid. Does nothing for
// a character that carries none. The live tick, replay and a dilated step all call it before the
// step reads it, so a step knows the fluid where it starts from.
void SampleImmersion(World& world, const CharacterMoverPool* movers, EntityId entity);

// SampleImmersion for every character simulated here that carries Immersion.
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
