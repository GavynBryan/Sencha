#pragma once

#include <anim/AnimContentState.h>
#include <anim/AnimDecisionLog.h>
#include <anim/AnimFactSubject.h>
#include <anim/AnimFacts.h>
#include <anim/AnimFlowState.h>
#include <anim/AnimPoseState.h>
#include <anim/AnimPresentationRequests.h>
#include <anim/AnimRequestSet.h>
#include <anim/AnimRig.h>
#include <anim/AnimRigComposition.h>
#include <anim/AnimSelectorState.h>
#include <anim/LimbGoals.h>
#include <world/ComponentSet.h>

class ComponentRegistrar;
class ConsoleRegistry;
class EngineSchedule;
class JobSystem;
class LoggingProvider;
class VerbDispatcher;
class World;

// An entity names its rig; the rig's binding decides which of the rest it carries.
// See docs/gameplay/animation.md, "Taking part".
using AnimationComponents = ComponentSet<
    AnimRig,
    AnimRigComposition,
    AnimDrawnPoseConsumer,
    AnimSimulatedPoseConsumer,
    AnimRequestSet,
    AnimPresentationRequests,
    AnimFacts,
    AnimFactsLarge,
    AnimFactHistory,
    AnimFactSubject,
    AnimSelectorState,
    AnimContentState,
    AnimEventCursor,
    AnimRequestReport,
    AnimFlowState,
    AnimPoseState,
    AnimDecisionLog,
    LimbGoals>;

void RegisterAnimationComponents(ComponentRegistrar& registrar);

// Layer tags every rig may name, an empty AnimFactProviders table and the
// AnimRequestJournal. Idempotent; installed before a game's vocabulary hook so a
// game's own layer tags and bindings land in the same registries.
void InstallAnimationVocabulary(World& world);

// anim.blend.override_cap, anim.trace and anim.risk over
// `world`; see docs/gameplay/animation.md. Registered once by its owner.
void RegisterAnimationConsole(ConsoleRegistry& console, World& world);

// Handed over rather than found: the host names the dispatcher events may use and
// the workers the pose pass forks onto.
struct AnimationHost
{
    // Null still produces and records events, each answered Unavailable.
    VerbDispatcher* Verbs = nullptr;
    // Registers `anim.events.gameplay_capacity` and `anim.events.cosmetic_capacity`;
    // null keeps the default capacities.
    ConsoleRegistry* Console = nullptr;
    // Whether this machine draws. One that does not plays no cosmetic event and no
    // presentation layer, and poses only what its simulation asks for.
    bool MachineDraws = true;
    // Null poses every entity inline.
    JobSystem* Jobs = nullptr;
};

// Fact gathering, selection, content resolution and events, in that order, then
// posing after movement for whatever reads a pose. Rigs resolve through the World's
// AnimRigBindings; `logging` reports a rig that fails to bind.
void RegisterAnimationSystems(EngineSchedule& schedule, LoggingProvider* logging = nullptr,
                              const AnimationHost& host = {});
