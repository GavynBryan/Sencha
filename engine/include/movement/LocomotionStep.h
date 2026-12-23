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
    // Its WishDir points where it does in the world, whichever way is up for the character.
    MovementIntent IntentInWorld;
    const ResolvedMovementTuning& Tuning;
    // The character's own.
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
