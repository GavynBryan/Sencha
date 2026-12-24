#include <anim/AnimPresentationPoseSystem.h>

#include "AnimPoseInputs.h"

#include <anim/AnimPosePool.h>
#include <app/GameContexts.h>
#include <ecs/World.h>

void AnimPresentationPoseSystem::PostFixed(PostFixedContext& ctx)
{
    PoseImpl(ctx.Entities, &ctx.Partitions, AnimClockAt(ctx.Entities, ctx.Time.TickIndex), ctx.Time.DeltaSeconds);
}

void AnimPresentationPoseSystem::Pose(World& world, AnimTick now, double tickSeconds)
{
    PoseImpl(world, nullptr, AnimClock::Uniform(now), tickSeconds);
}

void AnimPresentationPoseSystem::PoseImpl(World& world, const StoragePartitionSet* partitions, const AnimClock& clock,
                                          double tickSeconds)
{
    Inputs.clear();
    AnimRigBindings* bindings = world.TryGetResource<AnimRigBindings>();
    AnimPosePool* pool = world.TryGetResource<AnimPosePool>();
    if (bindings == nullptr || pool == nullptr || !world.IsRegistered<AnimPresentationRequests>())
        return;
    if (LastWorld != &world)
    {
        Presented.emplace(world);
        LastWorld = &world;
    }

    AnimPoseInputs inputs(world, *bindings, clock, tickSeconds);
    Presented->ForEachChunkIn(partitions, [&](auto& view) {
        const auto rigs = view.template Read<AnimRig>();
        const auto contents = view.template Read<AnimContentState>();
        auto states = view.template Write<AnimPoseState>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            AnimPoseInput input = inputs.Of(view.Entity(i), rigs[i], contents[i], states[i]);
            input.Slot = pool->Find(states[i].Slot, input.Entity);
            if (input.Sources.Skeleton != nullptr && input.Slot != nullptr && input.Slot->Simulated.HasCurrent)
                Inputs.push_back(input);
        }
    });
    Evaluation.Run(Inputs, &EvaluatePresentationPose);
}
