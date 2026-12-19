#include <movement/LocomotionSystem.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <movement/LocomotionMode.h>
#include <physics/PhysicsStepSystem.h>
#include <world/WorldGravity.h>

#include <utility>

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

    if (QueriedWorld != &world)
    {
        Characters.emplace(world);
        QueriedWorld = &world;
    }

    const Gravity gravity = GravityOf(world);
    CharacterMoverPool* movers = Physics != nullptr ? &Physics->GetCharacterMovers() : nullptr;
    const auto visit = [&](auto& view)
    {
        auto outputs = view.template Write<LocomotionOutput>();
        const auto movements = view.template Read<CharacterMovement>();
        const auto kinematics = view.template Read<KinematicState>();
        const auto supports = view.template Read<SupportState>();
        const auto intents = view.template Read<MovementIntent>();
        const auto tunings = view.template Read<ResolvedMovementTuning>();

        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const LocomotionStepFn step = modes->StepOf(movements[i].Mode);
            if (step == nullptr)
                continue;
            outputs[i] = step(world, view.Entity(i),
                              LocomotionStepInput{ .Motion = kinematics[i],
                                                   .Support = supports[i],
                                                   .Intent = intents[i],
                                                   .Tuning = tunings[i],
                                                   .Fall = gravity,
                                                   .Movers = movers,
                                                   .DeltaSeconds = dt });
        }
    };

    if (partitions != nullptr)
        Characters->ForEachChunkIn(*partitions, visit);
    else
        Characters->ForEachChunk(visit);
}

void LocomotionSystem::FixedLogic(FixedLogicContext& ctx)
{
    StepImpl(ctx.Entities, &ctx.Partitions, static_cast<float>(ctx.Time.DeltaSeconds));
}
