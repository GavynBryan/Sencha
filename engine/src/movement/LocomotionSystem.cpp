#include <movement/LocomotionSystem.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <movement/IntentInWorld.h>
#include <movement/LocomotionMode.h>
#include <physics/PhysicsStepSystem.h>
#include <world/GravityFrame.h>
#include <world/WorldGravity.h>

#include <utility>

namespace
{
    struct FallAndIntentInWorld
    {
        Gravity Fall;
        MovementIntent Intent;
    };

    // Asks about the whole turn: a frame turned only about up leaves the fall as it is and still turns the wish.
    FallAndIntentInWorld TakenIntoWorld(const Gravity& worldGravity, const MovementIntent& intent,
                                        const GravityFrame& frame)
    {
        if (TurnsNothing(frame))
            return { worldGravity, intent };
        return { GravityIn(worldGravity, frame), IntentInWorld(intent, frame) };
    }
}

void LocomotionSystem::Step(World& world, float dt)
{
    StepImpl(world, nullptr, dt);
}

void LocomotionSystem::StepImpl(World& world, const StoragePartitionSet* partitions, float dt)
{
    if (!world.IsRegistered<CharacterMovement>()
        || !world.IsRegistered<KinematicState>()
        || !world.IsRegistered<SupportState>()
        || !world.IsRegistered<MovementIntent>()
        || !world.IsRegistered<ResolvedMovementTuning>()
        || !world.IsRegistered<LocomotionOutput>())
    {
        return;
    }

    const LocomotionModeRegistry* modes = std::as_const(world).TryGetResource<LocomotionModeRegistry>();
    if (modes == nullptr)
        return;

    const Gravity worldGravity = WorldGravityOf(world);
    CharacterMoverPool* movers = Physics != nullptr ? &Physics->GetCharacterMovers() : nullptr;
    const auto visit = [&](auto& view)
    {
        auto outputs = view.template Write<LocomotionOutput>();
        const auto movements = view.template Read<CharacterMovement>();
        const auto kinematics = view.template Read<KinematicState>();
        const auto supports = view.template Read<SupportState>();
        const auto intents = view.template Read<MovementIntent>();
        const auto tunings = view.template Read<ResolvedMovementTuning>();
        const auto frames = view.template TryRead<GravityFrame>();

        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const FallAndIntentInWorld inWorld = TakenIntoWorld(worldGravity, intents[i], GravityFrameAt(frames, i));
            const LocomotionStepFn step = modes->StepOf(movements[i].Mode);
            if (step == nullptr)
            {
                // No mode answers for it, so it stands along its own up.
                outputs[i].UpAxis = inWorld.Fall.Up;
                continue;
            }
            outputs[i] = RunLocomotionStep(step, world, view.Entity(i),
                                           LocomotionStepInput{ .Motion = kinematics[i],
                                                                .Support = supports[i],
                                                                .Intent = inWorld.Intent,
                                                                .Tuning = tunings[i],
                                                                .Fall = inWorld.Fall,
                                                                .Movers = movers,
                                                                .DeltaSeconds = dt });
        }
    };

    if (partitions != nullptr)
        Characters.In(world).ForEachChunkIn(*partitions, visit);
    else
        Characters.In(world).ForEachChunk(visit);
}

void LocomotionSystem::FixedLogic(FixedLogicContext& ctx)
{
    StepImpl(ctx.Entities, &ctx.Partitions, static_cast<float>(ctx.Time.DeltaSeconds));
}
