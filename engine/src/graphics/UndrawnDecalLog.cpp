#include <graphics/UndrawnDecalLog.h>

#include <core/logging/Logger.h>

void UndrawnDecalLog::EndFrame(std::uint32_t undrawn, Logger& log)
{
    const RepeatedFailureLog::Report report = Frames.EndPeriod(undrawn);
    if (report.Started)
        log.Warn("Decals left undrawn: {} this frame; counting until none are", undrawn);
    if (report.Ended.has_value())
        log.Info("Decals are all drawn again after {} frames that left out {} in all", report.Ended->Periods,
                 report.Ended->Failures);
}
