#pragma once

#include <ecs/EntityId.h>
#include <movement/MovementIntent.h>
#include <world/WorldGravity.h>

class CharacterMoverPool;
class World;
struct KinematicState;
struct LocomotionOutput;
struct ResolvedMovementTuning;
struct SupportState;

// What every locomotion mode steps from. They are handed over rather than read off the
// entity because a replayed or dilated tick steps from its own.
struct LocomotionStepInput
{
    const KinematicState& Motion;
    const SupportState& Support;
    // Its WishDir is in world space (movement/IntentInWorld.h).
    MovementIntent Intent;
    const ResolvedMovementTuning& Tuning;
    // From the character's GravityFrame; the World's when it has none.
    Gravity Fall;
    // For a mode that looks at what is around the character; null where there is no physics.
    CharacterMoverPool* Movers = nullptr;
    float DeltaSeconds = 0.0f;
    // What carries the character is multiplied by this to keep its own speed in a dilated
    // character's time. Support already is.
    float CarryScale = 1.0f;
};

// One character's locomotion for one tick of a mode, live and replayed alike. The World and
// the entity are for what only that mode reads, such as its session.
using LocomotionStepFn = LocomotionOutput (*)(const World& world, EntityId entity, const LocomotionStepInput& input);

// What `step` answers, standing the character along its own up where the mode names none.
[[nodiscard]] LocomotionOutput RunLocomotionStep(LocomotionStepFn step, const World& world, EntityId entity,
                                                 const LocomotionStepInput& input);

// `answered` at length one, or `own` where it is zero or not finite.
[[nodiscard]] Vec3d UnitUpOr(const Vec3d& answered, const Vec3d& own);
