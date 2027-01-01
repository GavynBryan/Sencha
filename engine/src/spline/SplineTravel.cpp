#include <spline/SplineTravel.h>

#include <algorithm>
#include <cmath>

namespace
{
// What is no number, or none to go by, counts as nothing.
double AtLeastNothing(float value) { return std::isfinite(value) ? std::max(value, 0.0f) : 0.0; }
double Numbered(float value) { return std::isfinite(value) ? value : 0.0; }

// `acceleration` of zero is at once.
double Approach(double speed, double wanted, double acceleration, double seconds)
{
    const double change = acceleration * seconds;
    return change > 0.0 ? std::clamp(wanted, speed - change, speed + change) : wanted;
}

// The fastest it can go this tick and still brake in what is then left of `ahead`.
double FastestThatStops(double ahead, double braking, double seconds)
{
    if (braking == 0.0)
        return ahead / seconds;
    return braking * (std::sqrt(seconds * seconds + 2.0 * ahead / braking) - seconds);
}
} // namespace

bool CanStopWithin(const SplineTravel& from, const SplinePace& pace, double metres)
{
    constexpr double kHarder = 1.25; // as where a stretched spline brakes it slower than it was to
    constexpr double kRounding = 1e-3; // metres
    const double braking = AtLeastNothing(pace.Acceleration);
    const double speed = Numbered(from.Speed);
    return braking == 0.0 || speed * speed / (2.0 * braking) <= metres * kHarder + kRounding;
}

SplineTravel TravelTowards(const SplineTravel& from, const SplinePace& pace, double stop, double seconds)
{
    constexpr double kThere = 1e-5; // metres
    const double towards = stop < from.Distance ? -1.0 : 1.0;
    const double ahead = std::abs(stop - from.Distance);
    const double had = Numbered(from.Speed) * towards;
    const double acceleration = AtLeastNothing(pace.Acceleration);
    const bool overshoots = had > 0.0 && !CanStopWithin(from, pace, ahead);
    const double speed = overshoots ? Approach(had, 0.0, acceleration, seconds)
                                    : std::min(Approach(had, AtLeastNothing(pace.Speed), acceleration, seconds),
                                               FastestThatStops(ahead, acceleration, seconds));
    if (!overshoots && speed >= 0.0 && ahead - speed * seconds <= kThere)
        return { .Distance = stop, .Speed = 0.0f };
    return { .Distance = from.Distance + speed * towards * seconds, .Speed = static_cast<float>(speed * towards) };
}

SplineTravel TravelOn(const SplineTravel& from, const SplinePace& pace, bool backwards, double seconds)
{
    const double wanted = AtLeastNothing(pace.Speed) * (backwards ? -1.0 : 1.0);
    const double speed = Approach(Numbered(from.Speed), wanted, AtLeastNothing(pace.Acceleration), seconds);
    return { .Distance = from.Distance + speed * seconds, .Speed = static_cast<float>(speed) };
}
