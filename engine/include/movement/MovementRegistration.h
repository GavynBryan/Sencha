#pragma once

#include <abilities/AbilitySystem.h>
#include <components/StrideCycle.h>
#include <app/EngineSchedule.h>
#include <movement/FreeLocomotionSystem.h>
#include <movement/JumpState.h>
#include <movement/MovementIntent.h>
#include <movement/MovementModeSystems.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/LinkCrossing.h>
#include <movement/components/MotionChannels.h>
#include <movement/components/MovementSessions.h>
#include <movement/components/MovementTuning.h>
#include <world/ComponentSet.h>

class ComponentRegistrar;
class DataAssetCache;
class LoggingProvider;
class World;

//=============================================================================
// Movement registration
//
// Movement is built on the ability kit (tags/attributes/effects/abilities):
// the component setup pulls the kit in, and MoveSpeed is an attribute. The
// system pipeline consumes the kit's fixed-tick systems, so register those
// first (RegisterAbilityKitSystems) before RegisterMovementSystems.
//
// Jump is not among them. Anything that steers your own body inside the
// prediction window lives in the movement step, because a client replays those
// ticks from the records it kept; the ability layer is for actions the
// authority validates.
//=============================================================================

// The movement component vocabulary: the physical facts, this tick's request
// and resolved coefficients, and the contribution channels that compose into
// one motor request.
using MovementComponents = ComponentSet<
    MovementIntent,
    JumpState,
    KinematicState,
    SupportState,
    Immersion,
    CharacterMovement,
    MovementTuningSource,
    ResolvedMovementTuning,
    LocomotionOutput,
    MotionAxisOverride,
    MotionImpulse,
    MotionRequest,
    ModeTransitionRequest,
    MotionBursts,
    TetherSession,
    LocomotionModeLease,
    StrideCycle,
    ClingSession,
    FlightSession,
    LinkCrossing>;

// Registers MovementComponents after the ability kit's. Movement is built on
// the kit, so a caller cannot get one without the other.
void RegisterMovementComponents(ComponentRegistrar& registrar);

// The same components plus the per-World pieces a sealed vocabulary cannot
// carry: the movement.* tags and the LocomotionModeRegistry holding the
// built-in Free mode. Calls RegisterAbilityKit. No default abilities.
void RegisterMovementComponents(World& world);

// The registries a module's vocabulary hook declares into, and nothing that
// simulates: the ability kit's, the movement tags, and the locomotion mode
// registry with its one built-in mode. Idempotent. The runtime installs this
// before it calls the hook, and every editor World installs it before it
// replays the hook, so a name declared in one is a name declared in all.
void InstallMovementVocabulary(World& world);

void RegisterMovementRelocation(World& world);

// The default MoveSpeed attribute and the Jump ability/effects, authored as
// data.
void RegisterDefaultMovementAbilities(World& world);

// Convenience: RegisterMovementComponents + RegisterDefaultMovementAbilities.
void RegisterMovement(World& world);

// A character stays in its zone unless it carries CrossesZones.
void InstallMovementZoneCrossing(World& world);

// The built-in movement fixed-tick systems with the full pipeline order,
// including the interleaving edges onto the ability-kit systems. `dataAssets`
// backs the profile binding cache the tuning system resolves through, and
// `logging` is where a profile that fails to bind is reported. Call
// RegisterAbilityKitSystems first.
void RegisterMovementSystems(EngineSchedule& schedule, DataAssetCache& dataAssets,
                             LoggingProvider* logging = nullptr);

// Order the movement pipeline after a game's input system (which produces
// MovementIntent and queues ability activations). Register both first.
template <typename TInputSystem>
void OrderMovementAfterInput(EngineSchedule& schedule)
{
    schedule.After<AbilitySystem, TInputSystem>();
    schedule.After<FreeLocomotionSystem, TInputSystem>();
    schedule.After<ModeRequestCollectionSystem, TInputSystem>();
}
