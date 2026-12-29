#pragma once

#include <jobs/JobSystem.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// How many scratches a caller of ForEachIndex keeps for the `worker` its fn is given.
[[nodiscard]] inline std::size_t ForEachIndexWorkers(const JobSystem* jobs)
{
    return jobs != nullptr ? jobs->WorkerCount() + 1 : 1;
}

// Calls fn(0) .. fn(count - 1), `perJob` neighbouring indices to a job when `jobs` has workers and
// in order on the caller otherwise. The two agree when fn(i) writes only what belongs to i. A fn
// that takes a second argument is told which worker runs it, less than ForEachIndexWorkers.
template <typename Fn>
void ForEachIndex(JobSystem* jobs, std::uint32_t count, std::uint32_t perJob, const Fn& fn)
{
    const auto run = [&](std::uint32_t from, std::uint32_t to, [[maybe_unused]] std::size_t worker)
    {
        for (std::uint32_t i = from; i < to; ++i)
        {
            if constexpr (std::is_invocable_v<const Fn&, std::uint32_t, std::size_t>)
                fn(i, worker);
            else
                fn(i);
        }
    };
    if (jobs == nullptr || jobs->WorkerCount() == 0)
        return run(0, count, 0);
    jobs->ParallelFor((count + perJob - 1) / perJob, [&](std::uint32_t job)
                      { run(job * perJob, std::min(count, (job + 1) * perJob), jobs->CurrentWorkerIndex()); });
}
