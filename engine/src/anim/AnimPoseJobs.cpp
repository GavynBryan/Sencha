#include <anim/AnimPoseJobs.h>

void AnimPoseJobs::Run(std::span<const AnimPoseInput> inputs, Evaluate evaluate)
{
    Scratch.resize(Jobs.Workers());
    Jobs.Run(inputs.size(), [&](std::size_t entity, std::size_t worker) { evaluate(inputs[entity], Scratch[worker]); });
}
