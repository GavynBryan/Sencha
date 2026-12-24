#include "AnimPoseInputs.h"

#include <anim/AnimDecisionLog.h>
#include <anim/AnimSelectorState.h>
#include <anim/SkeletonCache.h>
#include <ecs/World.h>

#include <utility>

AnimPoseInputs::AnimPoseInputs(World& world, AnimRigBindings& bindings, const AnimClock& clock, double tickSeconds)
    : Entities(world)
    , Bindings(bindings)
    , Rigs(bindings, world)
    , Clock(clock)
    , TickSeconds(tickSeconds)
    , HasSelection(world.IsRegistered<AnimSelectorState>())
    , HasLog(world.IsRegistered<AnimDecisionLog>())
{
}

AnimPoseInput AnimPoseInputs::Of(EntityId entity, const AnimRig& rig, const AnimContentState& content,
                                 AnimPoseState& state)
{
    const AnimBoundRig* bound = Rigs.Resolve(rig.Rig);
    const SkeletonCache* skeletons = Bindings.SkeletonSource();
    const SkeletonData* skeleton = bound != nullptr && bound->Valid && bound->Skeleton.IsValid() && skeletons != nullptr
                                     ? skeletons->Get(bound->Skeleton)
                                     : nullptr;
    AnimPoseInput input;
    input.Entity = entity;
    if (skeleton == nullptr || skeleton->Joints.empty())
        return input;
    input.Sources = AnimPoseSources{ bound, Bindings.ClipSource(), skeleton };
    input.Content = &content;
    input.Selection = HasSelection ? std::as_const(Entities).TryGet<AnimSelectorState>(entity) : nullptr;
    input.State = &state;
    input.Log = HasLog ? Entities.TryGet<AnimDecisionLog>(entity) : nullptr;
    input.Now = Clock.For(entity);
    input.TickSeconds = TickSeconds;
    return input;
}
