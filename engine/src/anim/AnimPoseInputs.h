#pragma once

#include <anim/AnimClock.h>
#include <anim/AnimPoseEvaluation.h>
#include <anim/AnimRig.h>
#include <anim/AnimRigBinding.h>

class World;

// What posing an entity reads, resolved on the owner thread because bindings resolve
// through a shared cache.
class AnimPoseInputs
{
public:
    AnimPoseInputs(World& world, AnimRigBindings& bindings, const AnimClock& clock, double tickSeconds);

    // Everything but the slot. No skeleton in its sources while its rig has nothing to pose.
    [[nodiscard]] AnimPoseInput Of(EntityId entity, const AnimRig& rig, const AnimContentState& content,
                                   AnimPoseState& state);

private:
    World& Entities;
    AnimRigBindings& Bindings;
    AnimRigRunCache Rigs;
    const AnimClock& Clock;
    double TickSeconds = 0.0;
    bool HasSelection = false;
    bool HasLog = false;
};
