#pragma once

#include <ecs/EntityId.h>

#include <vector>

class CharacterMoverPool;
class PhysicsStepSystem;
class StoragePartitionSet;
class World;
struct CharacterCrouch;
struct FixedLogicContext;

// One step of `dt` actor seconds of a character's crouch: down while `wants`, and up again as far as there
// is room over it. Does nothing for a character that has no CharacterCrouch. The live tick and replay both
// call it, before locomotion.
void StepCrouch(World& world, CharacterMoverPool* movers, EntityId entity, bool wants, float dt);

// How far above its origin the character's eye is drawn, `alpha` of the way from the last step to this one.
[[nodiscard]] float DrawnEyeOffset(const CharacterCrouch& crouch, double alpha);

// Steps the crouch of every undilated character this machine simulates, and gives the others the height
// that arrived for them.
class CharacterCrouchSystem
{
public:
    explicit CharacterCrouchSystem(PhysicsStepSystem* physics)
        : Physics(physics)
    {
    }

    void FixedLogic(FixedLogicContext& ctx);
    void Step(World& world, const StoragePartitionSet& partitions, float dt);

private:
    PhysicsStepSystem* Physics;
    std::vector<EntityId> Crouching;
};
