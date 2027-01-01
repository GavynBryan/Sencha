#pragma once

#include <spline/SplineFollower.h>
#include <spline/SplineTravel.h>

#include <cstddef>
#include <optional>
#include <span>

// A stop as something on the curve meets it.
struct SplineStopPlace
{
    double Distance = 0.0; // metres along
    float Wait = 0.0f;     // seconds; what passes by does not stop for zero
};

struct SplineRoute
{
    double Length = 0.0; // more than zero
    bool Closed = false;
    SplineEnd AtEnd = SplineEnd::Stop;
    std::span<const SplineStopPlace> Stops;
};

struct SplineJourney
{
    SplineTravel Travel;
    bool Backwards = false; // the way it is to go, which it may have to turn for
    float WaitLeft = 0.0f;  // seconds
};

struct SplineJourneyStep
{
    SplineJourney Now;
    bool Jumped = false; // to the other end
    bool Arrived = false;
    std::optional<std::size_t> Stop; // where it arrived; none is an end with no stop there
};

// One tick along the route, waiting at each stop that asks for it.
[[nodiscard]] SplineJourneyStep TravelRoute(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace,
                                            double seconds);
// One tick on the way to one stop and no other: round a closed curve the way it goes, straight there on an open one.
[[nodiscard]] SplineJourneyStep TravelToStop(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace,
                                             std::size_t stop, double seconds);
// The stop at `distance`, to a millimetre.
[[nodiscard]] std::optional<std::size_t> StopAt(const SplineRoute& route, double distance);
