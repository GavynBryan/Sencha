#pragma once

#include <cstdint>
#include <optional>

// Reduces a failure that recurs every period (usually a frame) to one report
// when it starts and one when it stops.
class RepeatedFailureLog
{
public:
    struct Episode
    {
        std::uint64_t Failures = 0;
        std::uint32_t Periods = 0;
    };

    RepeatedFailureLog() = default;
    // For a failure that comes and goes: an episode ends only after this many quiet periods.
    explicit RepeatedFailureLog(std::uint32_t quietPeriodsToEnd)
        : QuietPeriodsToEnd(quietPeriodsToEnd)
    {
    }

    // What to log for one period: the failure that opened an episode, or the episode a quiet period closed.
    struct Report
    {
        bool Started = false;
        std::optional<Episode> Ended;
    };

    // True for the failure that opens an episode, the one worth logging in detail.
    [[nodiscard]] bool Record(std::uint64_t failures = 1)
    {
        Current.Failures += failures;
        FailedThisPeriod = true;
        const bool opens = !Open;
        Open = true;
        return opens;
    }

    // Closes the period. Returns the episode once enough whole periods pass without a failure.
    [[nodiscard]] std::optional<Episode> EndPeriod()
    {
        if (FailedThisPeriod)
        {
            ++Current.Periods;
            FailedThisPeriod = false;
            QuietPeriods = 0;
            return std::nullopt;
        }
        if (!Open || ++QuietPeriods < QuietPeriodsToEnd)
            return std::nullopt;
        const Episode ended = Current;
        Current = {};
        Open = false;
        return ended;
    }

    // Records `failures` when there are any, then closes the period.
    [[nodiscard]] Report EndPeriod(std::uint64_t failures)
    {
        const bool started = failures > 0 && Record(failures);
        return Report{ .Started = started, .Ended = EndPeriod() };
    }

private:
    std::uint32_t QuietPeriodsToEnd = 1;
    std::uint32_t QuietPeriods = 0;
    Episode Current;
    bool Open = false;
    bool FailedThisPeriod = false;
};
