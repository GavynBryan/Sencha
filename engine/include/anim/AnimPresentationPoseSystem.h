#pragma once

#include <anim/AnimClock.h>
#include <anim/AnimContentState.h>
#include <anim/AnimPoseJobs.h>
#include <anim/AnimPoseState.h>
#include <anim/AnimPresentationRequests.h>
#include <anim/AnimRig.h>
#include <anim/AnimRigComposition.h>
#include <ecs/Query.h>

#include <optional>
#include <vector>

class JobSystem;
class StoragePartitionSet;
class World;
struct PostFixedContext;

// Registered only where poses are drawn. Runs last over the pose the simulation is done
// with, and adds each rig's presentation layers to a copy for drawing.
class AnimPresentationPoseSystem
{
public:
    explicit AnimPresentationPoseSystem(JobSystem* jobs = nullptr) : Evaluation(jobs) {}

    void PostFixed(PostFixedContext& ctx);
    // Outside a schedule: tests.
    void Pose(World& world, AnimTick now, double tickSeconds);

private:
    void PoseImpl(World& world, const StoragePartitionSet* partitions, const AnimClock& clock, double tickSeconds);

    const World* LastWorld = nullptr;
    std::optional<Query<Read<AnimRig>, Read<AnimContentState>, Write<AnimPoseState>, With<AnimPresentationRequests>,
                        With<AnimDrawnPoseConsumer>>> Presented;
    std::vector<AnimPoseInput> Inputs;
    AnimPoseJobs Evaluation;
};
