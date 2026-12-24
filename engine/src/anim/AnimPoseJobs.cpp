#include <anim/AnimPoseJobs.h>

#include <jobs/JobSystem.h>

#include <algorithm>

namespace
{
    // Entities per job: enough to amortize the hand-off, few enough to spread
    // a small crowd across the workers.
    constexpr std::size_t kEntitiesPerJob = 8;
}

void AnimPoseJobs::Run(std::span<const AnimPoseInput> inputs, Evaluate evaluate)
{
    const std::size_t workers = Jobs != nullptr ? Jobs->WorkerCount() + 1 : 1;
    if (Scratch.size() < workers)
        Scratch.resize(workers);
    if (workers == 1 || inputs.size() <= kEntitiesPerJob)
    {
        for (const AnimPoseInput& input : inputs)
            evaluate(input, Scratch[0]);
        return;
    }
    const auto jobs = static_cast<std::uint32_t>((inputs.size() + kEntitiesPerJob - 1) / kEntitiesPerJob);
    Jobs->ParallelFor(jobs, [&](std::uint32_t job) {
        AnimPoseScratch& scratch = Scratch[Jobs->CurrentWorkerIndex()];
        const std::size_t begin = static_cast<std::size_t>(job) * kEntitiesPerJob;
        for (const AnimPoseInput& input : inputs.subspan(begin, std::min(kEntitiesPerJob, inputs.size() - begin)))
            evaluate(input, scratch);
    });
}
