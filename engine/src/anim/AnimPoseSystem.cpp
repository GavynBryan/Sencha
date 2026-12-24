#include <anim/AnimPoseSystem.h>

#include "AnimPoseInputs.h"

#include <anim/AnimPosePool.h>
#include <app/GameContexts.h>
#include <ecs/World.h>

#include <algorithm>

namespace
{
    // The entity's slot, shaped for its rig, so the jobs never resize one.
    void AssignSlot(AnimPosePool& pool, const AnimPoseInput& input)
    {
        AnimPosePool::Slot* slot = pool.Find(input.State->Slot, input.Entity);
        if (slot == nullptr)
        {
            input.State->Slot = pool.Allocate(input.Entity);
            slot = pool.Find(input.State->Slot, input.Entity);
        }
        slot->Shape(static_cast<std::uint32_t>(input.Sources.Skeleton->Joints.size()),
                    static_cast<std::uint32_t>(std::min(input.Sources.Rig->Layers.size(), kAnimMaxLayers)),
                    pool.RetainLayerPoses);
        slot->Skeleton = input.Sources.Rig->Skeleton;
    }
}

void AnimPoseSystem::PostFixed(PostFixedContext& ctx)
{
    PoseImpl(ctx.Entities, &ctx.Partitions, AnimClockAt(ctx.Entities, ctx.Time.TickIndex), ctx.Time.DeltaSeconds);
}

void AnimPoseSystem::Pose(World& world, AnimTick now, double tickSeconds)
{
    PoseImpl(world, nullptr, AnimClock::Uniform(now), tickSeconds);
}

void AnimPoseSystem::PoseImpl(World& world, const StoragePartitionSet* partitions, const AnimClock& clock,
                              double tickSeconds)
{
    Inputs.clear();
    AnimRigBindings* bindings = world.TryGetResource<AnimRigBindings>();
    if (bindings == nullptr || !world.IsRegistered<AnimRig>() || !world.IsRegistered<AnimPoseState>()
        || !world.IsRegistered<AnimContentState>())
        return;
    if (!world.HasResource<AnimPosePool>())
        world.AddResource<AnimPosePool>();
    if (LastWorld != &world)
    {
        Posing.emplace(world);
        LastWorld = &world;
    }

    AnimPosePool& pool = world.GetResource<AnimPosePool>();
    AnimPoseInputs inputs(world, *bindings, clock, tickSeconds);
    Posing->ForEachChunkIn(partitions, [&](auto& view) {
        const auto rigs = view.template Read<AnimRig>();
        const auto contents = view.template Read<AnimContentState>();
        auto states = view.template Write<AnimPoseState>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const AnimPoseInput input = inputs.Of(view.Entity(i), rigs[i], contents[i], states[i]);
            if (input.Sources.Skeleton == nullptr)
                continue;
            AssignSlot(pool, input);
            Inputs.push_back(input);
        }
    });

    // Only now: assigning a slot moves the others.
    for (AnimPoseInput& input : Inputs)
        input.Slot = pool.Find(input.State->Slot, input.Entity);
    Evaluation.Run(Inputs, &EvaluateSimulatedPose);
}
