#include <core/logging/ReachedLimits.h>

#include <core/logging/Logger.h>

#include <cassert>
#include <cstddef>

void LogReachedLimits(std::span<const ReachedLimit> limits, std::span<RepeatedFailureLog> episodes, Logger* log)
{
    assert(limits.size() == episodes.size());
    for (std::size_t i = 0; i < limits.size(); ++i)
    {
        const ReachedLimit& limit = limits[i];
        const RepeatedFailureLog::Report report = episodes[i].EndPeriod(limit.Times);
        if (log == nullptr)
            continue;
        if (report.Started)
            log->Warn("{} reached: {} {} this frame; counting until it has room", limit.Limit, limit.Times, limit.What);
        if (report.Ended.has_value())
            log->Info("{} has room again, after {} frames and {} {}", limit.Limit, report.Ended->Periods,
                      report.Ended->Failures, limit.What);
    }
}
