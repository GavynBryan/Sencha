#pragma once

#include <anim/AnimPoseEvaluation.h>
#include <jobs/EntityJobs.h>

#include <span>
#include <vector>

class JobSystem;

// Evaluates poses across jobs, or inline in list order without workers, which is the
// reference the parallel path must match.
class AnimPoseJobs
{
public:
    using Evaluate = void (*)(const AnimPoseInput& input, AnimPoseScratch& scratch);

    explicit AnimPoseJobs(JobSystem* jobs) : Jobs(jobs) {}

    // Each input names its own slot and state, which `evaluate` alone writes.
    void Run(std::span<const AnimPoseInput> inputs, Evaluate evaluate);

private:
    EntityJobs Jobs;
    // One per worker, kept so a steady state allocates nothing.
    std::vector<AnimPoseScratch> Scratch;
};
