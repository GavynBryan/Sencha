#pragma once

#include <jobs/JobSystem.h>

#include <algorithm>
#include <cstdint>

// Calls fn(0) .. fn(count - 1), `perJob` neighbouring indices to a job when `jobs` has workers and
// in order on the caller otherwise. The two agree when fn(i) writes only what belongs to i.
template <typename Fn>
void ForEachIndex(JobSystem* jobs, std::uint32_t count, std::uint32_t perJob, const Fn& fn)
{
    const auto run = [&](std::uint32_t from, std::uint32_t to)
    {
        for (std::uint32_t i = from; i < to; ++i)
            fn(i);
    };
    if (jobs == nullptr || jobs->WorkerCount() == 0)
        return run(0, count);
    jobs->ParallelFor((count + perJob - 1) / perJob, [&](std::uint32_t job)
                      { run(job * perJob, std::min(count, (job + 1) * perJob)); });
}
