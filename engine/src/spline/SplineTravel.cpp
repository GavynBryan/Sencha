#include <spline/SplineTravel.h>

#include <algorithm>
#include <cmath>

namespace
{
double SpeedAfter(const SplineTravel& from, const SplinePace& pace, double seconds)
{
    const double wanted = std::max(pace.Speed, 0.0f);
    if (pace.Acceleration <= 0.0f)
        return wanted;
    const double change = static_cast<double>(pace.Acceleration) * seconds;
    return std::clamp(wanted, std::max(from.Speed - change, 0.0), from.Speed + change);
}

// The fastest it can go this tick and still brake in what is then left of `ahead`.
double FastestThatStops(double ahead, const SplinePace& pace, double seconds)
{
    if (pace.Acceleration <= 0.0f)
        return ahead / seconds;
    const double braking = pace.Acceleration;
    return braking * (std::sqrt(seconds * seconds + 2.0 * ahead / braking) - seconds);
}
} // namespace

SplineTravel TravelTowards(const SplineTravel& from, const SplinePace& pace, double stop, double seconds)
{
    constexpr double kThere = 1e-5; // metres
    const double ahead = std::max(from.Backwards ? from.Distance - stop : stop - from.Distance, 0.0);
    const double speed = std::min(SpeedAfter(from, pace, seconds), FastestThatStops(ahead, pace, seconds));
    if (ahead - speed * seconds <= kThere)
        return { .Distance = stop, .Speed = 0.0f, .Backwards = from.Backwards };
    return { .Distance = from.Distance + (from.Backwards ? -speed : speed) * seconds,
             .Speed = static_cast<float>(speed),
             .Backwards = from.Backwards };
}

SplineTravel TravelOn(const SplineTravel& from, const SplinePace& pace, double seconds)
{
    const double speed = SpeedAfter(from, pace, seconds);
    return { .Distance = from.Distance + (from.Backwards ? -speed : speed) * seconds,
             .Speed = static_cast<float>(speed),
             .Backwards = from.Backwards };
}
