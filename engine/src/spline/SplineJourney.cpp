#include <spline/SplineJourney.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr double kAtStop = 1e-3; // metres

struct Halt
{
    double Ahead = 0.0;              // metres, the way it is to go
    std::optional<std::size_t> Stop; // none is an end
};

bool GoesRound(const SplineRoute& route) { return route.Closed || route.AtEnd == SplineEnd::StartAgain; }

double Wrapped(double distance, double length) { return distance - std::floor(distance / length) * length; }

std::optional<std::size_t> StopAt(const SplineRoute& route, double distance)
{
    for (std::size_t stop = 0; stop < route.Stops.size(); ++stop)
        if (IsAt(route, distance, stop))
            return stop;
    return std::nullopt;
}

// How far on `stop` is for one that goes round, all the way for one it stands at.
double AheadRound(const SplineRoute& route, const SplineJourney& from, std::size_t stop)
{
    const double ahead = Wrapped((route.Stops[stop].Distance - from.Travel.Distance) * (from.Backwards ? -1.0 : 1.0), route.Length);
    const bool stands = from.Travel.Speed == 0.0f && IsAt(route, from.Travel.Distance, stop);
    return stands && ahead <= kAtStop ? ahead + route.Length : ahead;
}

// How far on `stop` is, or none where it is behind or the journey stands at it.
std::optional<double> AheadOf(const SplineRoute& route, const SplineJourney& from, std::size_t stop)
{
    if (GoesRound(route))
        return AheadRound(route, from, stop);
    const double ahead = (route.Stops[stop].Distance - from.Travel.Distance) * (from.Backwards ? -1.0 : 1.0);
    const bool stands = from.Travel.Speed == 0.0f && IsAt(route, from.Travel.Distance, stop);
    return ahead < 0.0 || stands ? std::nullopt : std::optional(ahead);
}

// The first place it is to stand still at. A stop it came upon too fast is passed by.
std::optional<Halt> NextHalt(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace)
{
    std::optional<Halt> next;
    if (!GoesRound(route))
        next = Halt{ .Ahead = std::abs((from.Backwards ? 0.0 : route.Length) - from.Travel.Distance), .Stop = std::nullopt };
    for (std::size_t stop = 0; stop < route.Stops.size(); ++stop)
    {
        const std::optional<double> ahead = route.Stops[stop].Wait > 0.0f ? AheadOf(route, from, stop) : std::nullopt;
        if (ahead && (!next || *ahead < next->Ahead) && CanStopWithin(from.Travel, pace, *ahead))
            next = Halt{ .Ahead = *ahead, .Stop = stop };
    }
    return next;
}

// Back on the curve: round a closed one or one that starts again, and standing at the end of any other.
SplineJourneyStep OnCurve(const SplineRoute& route, SplineJourney now)
{
    SplineTravel& travel = now.Travel;
    if (travel.Distance >= 0.0 && travel.Distance <= route.Length)
        return { .Now = now };
    if (GoesRound(route))
    {
        travel.Distance = Wrapped(travel.Distance, route.Length);
        return { .Now = now, .Jumped = !route.Closed };
    }
    const double end = std::clamp(travel.Distance, 0.0, route.Length);
    const bool isAhead = (end == 0.0) == now.Backwards;
    travel = { .Distance = end, .Speed = 0.0f };
    return { .Now = now, .Arrived = isAhead, .Stop = isAhead ? StopAt(route, end) : std::nullopt };
}

SplineJourneyStep GoTo(const SplineRoute& route, SplineJourney from, const SplinePace& pace, const Halt& halt, double seconds)
{
    const double place = from.Travel.Distance + (from.Backwards ? -halt.Ahead : halt.Ahead);
    from.Travel = TravelTowards(from.Travel, pace, place, seconds);
    if (from.Travel != SplineTravel{ .Distance = place })
        return OnCurve(route, from);
    // A stop's own distance, however far round it came. On a curve that starts again that can be the other end of it.
    const std::optional<std::size_t> stop = halt.Stop ? halt.Stop : StopAt(route, place);
    if (halt.Stop)
        from.Travel.Distance = route.Stops[*halt.Stop].Distance;
    const bool jumped = !route.Closed && std::abs(from.Travel.Distance - place) > route.Length * 0.5;
    return { .Now = from, .Jumped = jumped, .Arrived = true, .Stop = stop };
}
} // namespace

bool IsAt(const SplineRoute& route, double distance, std::size_t stop)
{
    const double apart = std::abs(route.Stops[stop].Distance - distance);
    return apart <= kAtStop || (route.Closed && route.Length - apart <= kAtStop);
}

SplineJourneyStep TravelRoute(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace, double seconds)
{
    SplineJourney now = from;
    const auto standsAtEnd = [&] {
        return !route.Closed && now.Travel.Speed == 0.0f
            && std::abs(now.Travel.Distance - (now.Backwards ? 0.0 : route.Length)) <= kAtStop;
    };
    if (pace.Speed > 0.0f)
    {
        now.WaitLeft = std::max(from.WaitLeft - static_cast<float>(seconds), 0.0f);
        if (from.WaitLeft > 0.0f || (standsAtEnd() && route.AtEnd == SplineEnd::Stop))
            return { .Now = now };
        if (standsAtEnd() && route.AtEnd == SplineEnd::TurnBack)
            now.Backwards = !now.Backwards;
    }
    const std::optional<Halt> halt = pace.Speed > 0.0f ? NextHalt(route, now, pace) : std::nullopt;
    if (!halt)
    {
        now.Travel = TravelOn(now.Travel, pace, now.Backwards, seconds);
        return OnCurve(route, now);
    }
    SplineJourneyStep step = GoTo(route, now, pace, *halt, seconds);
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
    if (now.Travel.Speed == 0.0f && IsAt(route, now.Travel.Distance, stop))
    {
        now.Travel.Distance = place;
        return { .Now = now, .Arrived = true, .Stop = stop };
    }
    if (!route.Closed)
    {
        now.Backwards = place < now.Travel.Distance;
        return GoTo(route, now, pace, { .Ahead = std::abs(place - now.Travel.Distance), .Stop = stop }, seconds);
    }
    const double ahead = AheadRound(route, now, stop);
    // Too near to brake for, it is reached the next time round.
    return GoTo(route, now, pace, { .Ahead = CanStopWithin(now.Travel, pace, ahead) ? ahead : ahead + route.Length, .Stop = stop },
                seconds);
}
