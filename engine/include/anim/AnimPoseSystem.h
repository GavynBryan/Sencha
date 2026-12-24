#pragma once

#include <anim/AnimClock.h>
#include <anim/AnimContentState.h>
#include <anim/AnimPoseJobs.h>
#include <anim/AnimPoseState.h>
#include <anim/AnimRig.h>
#include <ecs/Query.h>

#include <cstddef>
#include <optional>
#include <vector>

class JobSystem;
class StoragePartitionSet;
class World;
struct PostFixedContext;

// Runs after movement on every machine and makes the pose the simulation reads, for
// each entity composed to carry one. Whatever changes that pose registers after this
// system and before AnimPresentationPoseSystem (docs/gameplay/animation.md, "Pose").
class AnimPoseSystem
{
public:
    explicit AnimPoseSystem(JobSystem* jobs = nullptr) : Evaluation(jobs) {}

    void PostFixed(PostFixedContext& ctx);
    // Outside a schedule: tests.
    void Pose(World& world, AnimTick now, double tickSeconds);

    [[nodiscard]] std::size_t Posed() const { return Inputs.size(); }

private:
    void PoseImpl(World& world, const StoragePartitionSet* partitions, const AnimClock& clock, double tickSeconds);

    const World* LastWorld = nullptr;
    std::optional<Query<Read<AnimRig>, Read<AnimContentState>, Write<AnimPoseState>>> Posing;
    std::vector<AnimPoseInput> Inputs;
    AnimPoseJobs Evaluation;
};
