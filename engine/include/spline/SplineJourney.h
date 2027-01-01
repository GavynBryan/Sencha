#pragma once

#include <spline/SplineFollower.h>
#include <spline/SplineStops.h>
#include <spline/SplineTravel.h>

#include <cstddef>
#include <optional>
#include <span>

struct SplineRoute
{
    double Length = 0.0; // more than zero
    bool Closed = false;
    SplineEnd AtEnd = SplineEnd::Stop;
    std::span<const SplineStopPlace> Stops;
};

// None where there is no spline or next to no way along it. Good until the spline or its stops are set again.
[[nodiscard]] std::optional<SplineRoute> SplineRouteOf(World& world, EntityId spline, SplineEnd atEnd);

struct SplineJourney
{
    SplineTravel Travel;
    bool Backwards = false; // the way it is to go, which it may have to brake and turn for
    float WaitLeft = 0.0f;  // seconds
};

struct SplineJourneyStep
{
    SplineJourney Now;
    bool Jumped = false; // to the other end
    bool Arrived = false;
    std::optional<std::size_t> Stop{}; // where it arrived; none is an end with no stop there
};

// One tick along the route, waiting at each stop that asks for it.
[[nodiscard]] SplineJourneyStep TravelRoute(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace,
                                            double seconds);
// One tick on the way to one stop and no other: round a closed curve the way it goes, straight there on an open one.
[[nodiscard]] SplineJourneyStep TravelToStop(const SplineRoute& route, const SplineJourney& from, const SplinePace& pace,
                                             std::size_t stop, double seconds);
// To a millimetre.
[[nodiscard]] bool IsAt(const SplineRoute& route, double distance, std::size_t stop);
