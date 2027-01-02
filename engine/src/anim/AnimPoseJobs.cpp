#include <anim/AnimPoseJobs.h>

#include <jobs/ForEachIndex.h>

void AnimPoseJobs::Run(std::span<const AnimPoseInput> inputs, Evaluate evaluate)
{
    Scratch.resize(ForEachIndexWorkers(Jobs));
    const auto count = static_cast<std::uint32_t>(inputs.size());
    ForEachIndex(count > kPosesPerJob ? Jobs : nullptr, count, kPosesPerJob,
                 [&](std::uint32_t entity, std::size_t worker) { evaluate(inputs[entity], Scratch[worker]); });
}
