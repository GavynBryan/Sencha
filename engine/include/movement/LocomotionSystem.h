#pragma once

#include <ecs/Query.h>
#include <ecs/World.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MotionChannels.h>
#include <movement/components/MovementTuning.h>
#include <movement/MovementIntent.h>
#include <time/ActorTime.h>

#include <optional>

class PhysicsStepSystem;
class StoragePartitionSet;
struct FixedLogicContext;

// Writes every character's LocomotionOutput, by the step its mode registered. One whose
// time runs at another rate is DilatedCharacterStepSystem's.
class LocomotionSystem
{
public:
    explicit LocomotionSystem(PhysicsStepSystem* physics = nullptr)
        : Physics(physics)
    {
    }

    void FixedLogic(FixedLogicContext& ctx);

    // Whole-world overload for tests; the scheduled path visits only the
    // partitions participating this tick.
    void Step(World& world, float dt);

private:
    void StepImpl(World& world, const StoragePartitionSet* partitions, float dt);

    PhysicsStepSystem* Physics;
    const World* QueriedWorld = nullptr;
    std::optional<Query<Write<LocomotionOutput>,
                        Read<CharacterMovement>,
                        Read<KinematicState>,
                        Read<SupportState>,
                        Read<MovementIntent>,
                        Read<ResolvedMovementTuning>,
                        Without<ActorTimeDilated>>> Characters;
};
