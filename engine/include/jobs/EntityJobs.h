#pragma once

#include <jobs/JobSystem.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

// Runs something for each of many entities, several to a job, or in list order without workers, which is the reference
// the parallel path must match. A list that runs in order allocates nothing.
class EntityJobs
{
public:
    explicit EntityJobs(JobSystem* jobs) : Jobs(jobs) {}

    // How many scratches a caller keeps: the `worker` that `run` is given is less than this.
    [[nodiscard]] std::size_t Workers() const { return Jobs != nullptr ? Jobs->WorkerCount() + 1 : 1; }

    // `run` takes the entity's place in the list, then the worker.
    template <typename Each>
    void Run(std::size_t entities, const Each& run) const
    {
        if (Workers() == 1 || entities <= kEntitiesPerJob)
        {
            for (std::size_t entity = 0; entity < entities; ++entity)
                run(entity, std::size_t{ 0 });
            return;
        }
        const auto jobs = static_cast<std::uint32_t>((entities + kEntitiesPerJob - 1) / kEntitiesPerJob);
        Jobs->ParallelFor(jobs, [&](std::uint32_t job) {
            const std::size_t begin = static_cast<std::size_t>(job) * kEntitiesPerJob;
            for (std::size_t entity = begin; entity < std::min(begin + kEntitiesPerJob, entities); ++entity)
                run(entity, static_cast<std::size_t>(Jobs->CurrentWorkerIndex()));
        });
    }

private:
    // Enough to amortize the hand-off, few enough to spread a small crowd across the workers.
    static constexpr std::size_t kEntitiesPerJob = 8;

    JobSystem* Jobs = nullptr;
};
