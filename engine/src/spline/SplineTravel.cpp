#include <spline/SplineTravel.h>

#include <algorithm>
#include <cmath>

namespace
{
// What is no number, or none to go by, counts as nothing.
double AtLeastNothing(float value) { return std::isfinite(value) ? std::max(value, 0.0f) : 0.0; }

double SpeedAfter(const SplineTravel& from, const SplinePace& pace, double seconds)
{
    const double wanted = AtLeastNothing(pace.Speed);
    const double had = AtLeastNothing(from.Speed);
    const double change = AtLeastNothing(pace.Acceleration) * seconds;
    return change > 0.0 ? std::clamp(wanted, std::max(had - change, 0.0), had + change) : wanted;
}

// The fastest it can go this tick and still brake in what is then left of `ahead`.
double FastestThatStops(double ahead, const SplinePace& pace, double seconds)
{
    const double braking = AtLeastNothing(pace.Acceleration);
    if (braking == 0.0)
        return ahead / seconds;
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
