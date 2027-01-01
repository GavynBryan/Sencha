#pragma once

#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <math/Vec.h>
#include <movement/components/MotionChannels.h>
#include <movement/components/HeldMotion.h>
#include <time/ActorTime.h>

#include <cstdint>
#include <optional>
#include <vector>

class StoragePartitionSet;
class World;
struct FixedLogicContext;

// The engine's kinds of held motion, burst then tether (movement/HeldMotionKinds.h),
// and the record a predicting client keeps of them. Idempotent; part of the
// movement vocabulary every World that steps a character installs.
void InstallHeldMotion(World& world);

// A character's held motion over one step of `dt` actor seconds, forced into
// `overrides` over what locomotion, actions and root motion asked for: each
// kind in turn, so the live bursts' velocities summed, then the pull of its
// active tether or, with none, its tightest leash, never past taut in a step.
// The live tick and replay both step held motion through this one function. It
// writes each kind's progress and never its holds, so a replayed tick given the
// holds of its live tick does what that tick did. `up` is the unit up this
// tick's locomotion answered with.
void StepHeldMotion(World& world, EntityId entity, MotionAxisOverride& overrides, float dt, Vec3d up);

// Empties what the step finished -- a burst whose time is up, a reel that has
// arrived, a leash whose holder or anchor is gone -- so its holder finds it let
// go of. Run after the live tick's step, never a replay's.
void LetGoOfFinishedHeldMotion(World& world, EntityId character);

// Whether the entity `tether` follows has ended. Its holder still has to let go.
[[nodiscard]] bool AnchorGone(const World& world, const Tether& tether);

// Whether anything holds the character's motion now.
[[nodiscard]] bool HoldsMotion(const MotionBursts& bursts, const TetherSession& tether);

// Puts `character` on a leash, or moves the one `leash.Owner` already has it on.
// False when every leash is taken, or it cannot be tethered.
bool HoldLeash(World& world, EntityId character, const Tether& leash);
void ReleaseLeash(World& world, EntityId character, const LeaseOwner& owner);

// Steps the held motion of every undilated character after root motion and
// before composition. First it records what holds the character this World
// predicts, for a correction to replay its ticks with (HeldMotionHistory).
class HeldMotionSystem
{
public:
    void FixedLogic(FixedLogicContext& ctx);
    // Whole-world overload for tests; `tick` is the fixed tick being stepped.
    void Step(World& world, float dt, std::uint64_t tick = 0);

private:
    void StepImpl(World& world, const StoragePartitionSet* partitions, float dt, std::uint64_t tick);

    std::vector<EntityId> Held;
    const World* LastWorld = nullptr;
    std::optional<Query<Read<MotionBursts>, Read<TetherSession>, Without<ActorTimeDilated>>> Characters;
};
