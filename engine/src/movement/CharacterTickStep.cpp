#include <movement/CharacterTickStep.h>

#include <ecs/World.h>
#include <movement/CharacterTuning.h>
#include <movement/CrouchStep.h>
#include <movement/IntentInWorld.h>
#include <movement/FootfallSystem.h>
#include <movement/JumpExecutionSystem.h>
#include <movement/JumpState.h>
#include <movement/ImmersionSampling.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/RootMotionSource.h>
#include <movement/MotionComposition.h>
#include <movement/HeldMotionStep.h>
#include <movement/SwimLocomotion.h>
#include <movement/components/CharacterCrouch.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MotionChannels.h>
#include <movement/components/MovementTuning.h>
#include <movement/MovementIntent.h>
#include <movement/MovementProfileBindingCache.h>
#include <physics/CharacterMoverPool.h>
#include <world/ComponentSet.h>
#include <world/GravityFrame.h>
#include <time/ActorTime.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/TransformComponents.h>

#include <cmath>
#include <utility>

bool CharacterTickSubject(const World& world, EntityId entity)
{
    // Read-only for the same reason as below: asking what something is must not
    // mark a chunk's column changed.
    return world.TryGet<CharacterMovement>(entity) != nullptr;
}

namespace
{
    // Read-only: asking which rules a character moves under must not mark its column changed.
    LocomotionStepFn LocomotionStepOf(const World& world, EntityId entity)
    {
        const CharacterMovement* movement = world.TryGet<CharacterMovement>(entity);
        const LocomotionModeRegistry* modes = world.TryGetResource<LocomotionModeRegistry>();
        return movement != nullptr && modes != nullptr ? modes->StepOf(movement->Mode) : nullptr;
    }
}

bool CharacterTickModeSupported(const World& world, EntityId entity)
{
    return LocomotionStepOf(world, entity) != nullptr;
}

// Each is advanced by the step below except two, resumed so that a correction puts back the
// authority's: the mode, which an arbiter chooses, and the gravity frame. The step follows from both.
using CharacterTickResumedComponents = ComponentSet<
    KinematicState, SupportState, LocalTransform, JumpState, CharacterCrouch, MotionBursts, MotionBurstProgress,
    TetherSession, TetherProgress, LinkCrossing, RelocationSerial, RelocationTurns, CharacterMovement,
    ResolvedMovementTuning, GravityFrame>;

bool CharacterTickResumes(ComponentTypeId type)
{
    return CharacterTickResumedComponents::Contains(type);
}

namespace
{
    // What every step of one character's tick shares.
    struct CharacterTick
    {
        CharacterMoverPool* Movers = nullptr;
        const MovementIntent& Intent;
        // Null when nothing carries the character this tick.
        const RootMotionSample* RootMotion = nullptr;
        // Actor seconds.
        float StepSeconds = 0.0f;
        float TimeScale = 1.0f; // actor seconds to one of the world's
    };

    // A sweep against nothing, so a configuration without physics still advances.
    bool MoveUnobstructed(World& world, EntityId entity, const MotionRequest& request, float dt,
                          CharacterSweep& swept)
    {
        if (KinematicState* motion = world.TryGet<KinematicState>(entity))
            motion->Velocity = request.Velocity;
        LocalTransform* pose = world.TryGet<LocalTransform>(entity);
        if (pose == nullptr)
            return false;
        swept.From = pose->Value.Position;
        pose->Value.Position = pose->Value.Position + request.Velocity * dt;
        if (request.TurnRadians != 0.0f)
            pose->Value.Rotation = (Quat<float>::FromAxisAngle(request.UpAxis, request.TurnRadians)
                                    * pose->Value.Rotation)
                                       .Normalized();
        swept.To = pose->Value.Position;
        return true;
    }

    // Free and swim keep no session, so a step changes between them with nothing to hand over. Any other
    // change is the arbiter's.
    void ChooseSwimMode(World& world, EntityId entity)
    {
        if (const LocomotionModeId mode = SwimModeFor(world, entity);
            mode != std::as_const(world).TryGet<CharacterMovement>(entity)->Mode)
            world.TryGet<CharacterMovement>(entity)->Mode = mode;
    }

    // One complete step -- immersion, mode, tuning, crouch, locomotion, jump, root motion,
    // composition, sweep, link crossing -- covering `span` of the tick.
    void StepOnce(World& world, EntityId entity, const CharacterTick& tick,
                  const CharacterTickContributions* contributions, SweepSpan span)
    {
        const float dt = tick.StepSeconds;
        const KinematicState* motion = std::as_const(world).TryGet<KinematicState>(entity);
        const SupportState* support = std::as_const(world).TryGet<SupportState>(entity);
        ResolvedMovementTuning* tuning = world.TryGet<ResolvedMovementTuning>(entity);
        if (motion == nullptr || support == nullptr || tuning == nullptr)
            return;
        SampleImmersion(world, tick.Movers, entity);
        ChooseSwimMode(world, entity);
        const LocomotionStepFn step = LocomotionStepOf(world, entity);
        if (step == nullptr)
            return;
        // Resolved per step, as it is per live tick: the last step may have left the ground.
        if (MovementProfileBindingCache* bindings = world.TryGetResource<MovementProfileBindingCache>())
            *tuning = ResolveCharacterTuning(world, entity, &tick.Intent, *bindings, /*bindError*/ nullptr).Tuning;
        StepCrouch(world, tick.Movers, entity, tick.Intent.Crouch, dt);
        // Scales what carries the character, so a dilated one on a platform or in a stream
        // moves with it at its speed.
        const float carryScale = 1.0f / tick.TimeScale;
        SupportState carried = *support;
        carried.SurfaceVelocity = carried.SurfaceVelocity * carryScale;

        // Asked per step, as the live tick asks per tick: what the last step did may have turned the character.
        const MovementIntent intentInWorld = IntentInWorld(world, entity, tick.Intent);
        const LocomotionOutput locomotion = RunLocomotionStep(
            step, world, entity,
            LocomotionStepInput{ .Motion = *motion, .Support = carried, .Intent = intentInWorld,
                                 .Tuning = *tuning, .Fall = GravityOf(world, entity), .Movers = tick.Movers,
                                 .DeltaSeconds = dt, .CarryScale = carryScale });

        // The mailboxes are rebuilt per step rather than read off the entity: the
        // live tick clears them during composition, so a step that inherited them
        // would apply a jump twice.
        // What producers wrote this tick joins first, as it does on the live tick;
        // the jump only claims an up channel nothing has.
        MotionAxisOverride overrides = contributions != nullptr ? contributions->Overrides : MotionAxisOverride{};
        if (JumpState* jump = world.TryGet<JumpState>(entity))
        {
            float up = 0.0f;
            if (StepJump(carried, *tuning, tick.Intent.Jump, dt, *jump, up) && !overrides.HasUp)
            {
                NoteJumped(world, entity, true);
                overrides.UpVelocity = up;
                overrides.HasUp = true;
            }
        }
        if (tick.RootMotion != nullptr)
            ApplyRootMotion(overrides, *tick.RootMotion);
        StepHeldMotion(world, entity, overrides, dt, locomotion.UpAxis);

        const MotionRequest motionRequest = ComposeMotion(locomotion, &carried, overrides,
                                                          contributions != nullptr ? contributions->Impulse
                                                                                   : MotionImpulse{});
        // Bulk characters keep the request the motor drove; a stepped one keeps its
        // last step's, so readers of the next tick see the same fact either way.
        if (MotionRequest* stored = world.TryGet<MotionRequest>(entity))
            *stored = motionRequest;

        CharacterSweep swept;
        const CharacterTime time{ .Seconds = dt, .Scale = tick.TimeScale };
        const bool moved = tick.Movers != nullptr ? tick.Movers->Step(world, entity, motionRequest, time, &swept)
                                                  : MoveUnobstructed(world, entity, motionRequest, dt, swept);
        if (moved)
            AdvanceLinkCrossing(world, tick.Movers, entity, swept.From, swept.To, span, intentInWorld.WishDir);
    }
}

void StepScaledCharacterTick(World& world,
                             CharacterMoverPool* movers,
                             EntityId entity,
                             const MovementIntent& intent,
                             std::uint64_t authorityTick,
                             float fixedDeltaSeconds,
                             std::int64_t scaleQ16,
                             const CharacterTickContributions* contributions)
{
    NoteJumped(world, entity, false);
    if (!CharacterTickModeSupported(world, entity) || scaleQ16 <= 0)
        return;
    const double scale = ActorScaleValue(scaleQ16);
    const int substeps = scale > 1.0 ? static_cast<int>(std::ceil(scale)) : 1;
    // Asked again rather than remembered, so a replayed tick is carried by what the
    // source says now -- after a correction, not before it. Each substep turns its share.
    RootMotionSample rootMotion;
    const bool carried = SampleRootMotion(world, entity, authorityTick, fixedDeltaSeconds, rootMotion);
    rootMotion.TurnRadians /= static_cast<float>(substeps);
    const CharacterTick tick{
        .Movers = movers,
        .Intent = intent,
        .RootMotion = carried ? &rootMotion : nullptr,
        .StepSeconds = static_cast<float>(fixedDeltaSeconds * scale / substeps),
        .TimeScale = static_cast<float>(scale),
    };
    const CharacterCrouch* crouch = std::as_const(world).TryGetIfRegistered<CharacterCrouch>(entity);
    const float lowered = crouch != nullptr ? crouch->Lowered : 0.0f;
    for (int i = 0; i < substeps; ++i)
        StepOnce(world, entity, tick, i == 0 ? contributions : nullptr,
                 SweepSpan{ .Begin = static_cast<float>(i) / substeps, .End = static_cast<float>(i + 1) / substeps });
    // Drawn over the whole tick, as its place is.
    if (substeps > 1 && crouch != nullptr && crouch->LoweredBefore != lowered)
        world.TryGet<CharacterCrouch>(entity)->LoweredBefore = lowered;
}

void StepCharacterTick(World& world,
                       CharacterMoverPool* movers,
                       EntityId entity,
                       const MovementIntent& intent,
                       std::uint64_t tick,
                       float fixedDeltaSeconds)
{
    StepScaledCharacterTick(world, movers, entity, intent, tick, fixedDeltaSeconds, kActorTimeOne);
}
