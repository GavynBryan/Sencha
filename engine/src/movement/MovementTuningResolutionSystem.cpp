#include <movement/MovementTuningResolutionSystem.h>

#include <app/GameContexts.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/CharacterTuning.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementProfileBindingCache.h>

#include <string>
#include <utility>

void MovementTuningResolutionSystem::Step(World& world)
{
    StepImpl(world, nullptr);
}

void MovementTuningResolutionSystem::StepImpl(World& world,
                                              const StoragePartitionSet* partitions)
{
    if (DataAssets == nullptr
        || !world.IsRegistered<CharacterMovement>()
        || !world.IsRegistered<ResolvedMovementTuning>())
    {
        return;
    }

    GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    LocomotionModeRegistry* modes = world.TryGetResource<LocomotionModeRegistry>();
    if (tags == nullptr || modes == nullptr)
        return;

    MovementProfileBindingCache* bindings = world.TryGetResource<MovementProfileBindingCache>();
    if (bindings == nullptr)
        bindings = &world.AddResource<MovementProfileBindingCache>(*DataAssets, *tags, *modes);

    if (QueriedWorld != &world)
    {
        Characters.emplace(world);
        QueriedWorld = &world;
    }

    const auto visit = [&](auto& view)
    {
        auto tunings = view.template Write<ResolvedMovementTuning>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const EntityId entity = view.Entity(i);
            std::string bindError;
            tunings[i] = ResolveCharacterTuning(world, entity, std::as_const(world).TryGet<MovementIntent>(entity),
                                                *bindings, &bindError).Tuning;
            if (!bindError.empty() && Logging != nullptr)
            {
                Logging->GetLogger<MovementTuningResolutionSystem>().Error(
                    "Movement profile failed to bind ({}); this character is "
                    "moving on engine defaults, not on its authored tuning.",
                    bindError);
            }
        }
    };

    if (partitions != nullptr)
        Characters->ForEachChunkIn(*partitions, visit);
    else
        Characters->ForEachChunk(visit);
}

void MovementTuningResolutionSystem::FixedLogic(FixedLogicContext& ctx)
{
    StepImpl(ctx.Entities, &ctx.Partitions);
}
