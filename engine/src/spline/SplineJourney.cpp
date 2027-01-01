#include <spline/SplineJourney.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr double kAtStop = 1e-3; // metres

double Wrapped(double distance, double length) { return distance - std::floor(distance / length) * length; }

// How far on `stop` is the way the journey goes, all the way round for one it stands at. Below zero is behind.
double Ahead(const SplineRoute& route, const SplineJourney& from, double stop)
{
    const double ahead = (stop - from.Travel.Distance) * (from.Backwards ? -1.0 : 1.0);
    if (!route.Closed)
        return ahead;
    const double round = Wrapped(ahead, route.Length);
    return round <= kAtStop ? round + route.Length : round;
}

struct Halt
{
    double Ahead = 0.0;
    std::optional<std::size_t> Stop;
};

// The first place it is to stand still at, that it can still brake for.
std::optional<Halt> NextHalt(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace)
{
    std::optional<Halt> next;
    if (!route.Closed && route.AtEnd != SplineEnd::StartAgain)
        next = Halt{ .Ahead = Ahead(route, from, from.Backwards ? 0.0 : route.Length), .Stop = std::nullopt };
    for (std::size_t stop = 0; stop < route.Stops.size(); ++stop)
    {
        const double ahead = Ahead(route, from, route.Stops[stop].Distance);
        const bool isCloser = !next || ahead < next->Ahead || (ahead == next->Ahead && !next->Stop);
        if (route.Stops[stop].Wait > 0.0f && ahead > kAtStop && isCloser && CanStopWithin(from.Travel, pace, ahead))
            next = Halt{ .Ahead = ahead, .Stop = stop };
    }
    return next;
}

// Back on the curve: round a closed one or one that starts again, and standing at the end of any other.
SplineJourneyStep OnCurve(const SplineRoute& route, SplineJourney now)
{
    double& distance = now.Travel.Distance;
    const bool isPast = distance < 0.0 || distance > route.Length;
    if (!isPast)
        return { .Now = now };
    if (route.Closed || route.AtEnd == SplineEnd::StartAgain)
    {
        distance = Wrapped(distance, route.Length);
        return { .Now = now, .Jumped = !route.Closed };
    }
    now.Travel = { .Distance = std::clamp(distance, 0.0, route.Length), .Speed = 0.0f };
    return { .Now = now };
}

SplineJourneyStep GoTo(const SplineRoute& route, SplineJourney from, const SplinePace& pace, const Halt& halt, double seconds)
{
    const double place = from.Travel.Distance + (from.Backwards ? -halt.Ahead : halt.Ahead);
    from.Travel = TravelTowards(from.Travel, pace, place, seconds);
    const bool arrived = from.Travel == SplineTravel{ .Distance = place };
    // A stop's own distance, so that what stands there is there however far round it came.
    if (arrived && halt.Stop)
        from.Travel.Distance = route.Stops[*halt.Stop].Distance;
    SplineJourneyStep step = OnCurve(route, from);
    step.Arrived = arrived;
    step.Stop = arrived ? halt.Stop : std::nullopt;
    return step;
}

bool IsAtEndAhead(const SplineRoute& route, const SplineJourney& now)
{
    return !route.Closed && std::abs(now.Travel.Distance - (now.Backwards ? 0.0 : route.Length)) <= kAtStop;
}
} // namespace

std::optional<std::size_t> StopAt(const SplineRoute& route, double distance)
{
    const auto there = std::ranges::find_if(route.Stops, [&](const SplineStopPlace& stop) {
        const double apart = std::abs(stop.Distance - distance);
        return apart <= kAtStop || (route.Closed && route.Length - apart <= kAtStop);
    });
    return there != route.Stops.end() ? std::optional(static_cast<std::size_t>(there - route.Stops.begin())) : std::nullopt;
}

SplineJourneyStep TravelRoute(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace, double seconds)
{
    SplineJourney now = from;
    if (pace.Speed > 0.0f && from.WaitLeft > 0.0f)
    {
        now.WaitLeft = std::max(from.WaitLeft - static_cast<float>(seconds), 0.0f);
        return { .Now = now };
    }
    const bool turnsBack = route.AtEnd == SplineEnd::TurnBack;
    const bool wasAtEnd = IsAtEndAhead(route, now) && now.Travel.Speed == 0.0f;
    if (wasAtEnd && turnsBack && pace.Speed > 0.0f)
        now.Backwards = !now.Backwards;
    const std::optional<Halt> halt = pace.Speed > 0.0f ? NextHalt(route, now, pace) : std::nullopt;
    if (!halt)
    {
        now.Travel = TravelOn(now.Travel, pace, now.Backwards, seconds);
        return now.Travel.Speed == 0.0f ? SplineJourneyStep{ .Now = now } : OnCurve(route, now);
    }
    SplineJourneyStep step = GoTo(route, now, pace, *halt, seconds);
    // One that stays at the end arrived there once.
    step.Arrived = step.Arrived && !(wasAtEnd && !turnsBack);
    if (step.Stop)
        step.Now.WaitLeft = route.Stops[*step.Stop].Wait;
    return step;
}

SplineJourneyStep TravelToStop(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace, std::size_t stop,
                               double seconds)
{
    SplineJourney now = from;
    now.WaitLeft = 0.0f;
    const double place = route.Stops[stop].Distance;
    if (now.Travel.Speed == 0.0f && StopAt({ .Length = route.Length, .Closed = route.Closed, .Stops = { &route.Stops[stop], 1 } },
                                           now.Travel.Distance))
    {
        now.Travel.Distance = place;
        return { .Now = now, .Arrived = true, .Stop = stop };
    }
    if (!route.Closed)
        now.Backwards = place < now.Travel.Distance;
    double ahead = Ahead(route, now, place);
    if (route.Closed && !CanStopWithin(now.Travel, pace, ahead))
        ahead += route.Length;
    return GoTo(route, now, pace, { .Ahead = ahead, .Stop = stop }, seconds);
}
