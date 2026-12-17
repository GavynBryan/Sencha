#pragma once

#include <ecs/World.h>
#include <math/Vec.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MotionChannels.h>
#include <movement/components/MovementTuning.h>

struct FixedLogicContext;
struct MovementIntent;

[[nodiscard]] LocomotionOutput StepFreeLocomotion(const KinematicState& kinematic,
                                                  const SupportState& support,
                                                  const MovementIntent& intent,
                                                  const ResolvedMovementTuning& tuning,
                                                  Vec3d gravity,
                                                  Vec3d upAxis,
                                                  float dt);

class FreeLocomotionSystem
{
public:
    void FixedLogic(FixedLogicContext& ctx);

    // Whole-world overload for tests; the scheduled path visits only the
    // partitions participating this tick.
    void Step(World& world, float dt);

private:
    void StepImpl(World& world, const class StoragePartitionSet* partitions, float dt);
};
