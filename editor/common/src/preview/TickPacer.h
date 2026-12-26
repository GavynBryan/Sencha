#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// How many ticks are due as time passes, while it plays, at a speed somebody sets.
class TickPacer
{
public:
    static constexpr double kSlowest = 1.0 / 16.0;
    static constexpr double kFastest = 8.0;

    void Play() { Playing = true; }
    void Pause()
    {
        Playing = false;
        ForgetPart();
    }
    [[nodiscard]] bool IsPlaying() const { return Playing; }

    [[nodiscard]] bool SetSpeed(double speed)
    {
        if (!(speed >= kSlowest) || speed > kFastest)
            return false;
        Rate = speed;
        return true;
    }
    [[nodiscard]] double Speed() const { return Rate; }

    // Those past `most` are dropped rather than caught up after a stall.
    [[nodiscard]] std::uint64_t Due(double wallSeconds, double ticksPerSecond, std::uint64_t most)
    {
        if (!Playing)
            return 0;
        Part = std::min(Part + wallSeconds * Rate * ticksPerSecond, static_cast<double>(most));
        const double whole = std::floor(Part);
        Part -= whole;
        return static_cast<std::uint64_t>(whole);
    }
    // Of a tick, due but not yet whole.
    void ForgetPart() { Part = 0.0; }

private:
    double Part = 0.0;
    double Rate = 1.0;
    bool Playing = false;
};
