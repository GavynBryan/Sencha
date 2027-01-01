#pragma once

// How far along a curve something is, in metres, and how fast it goes there: below zero towards the curve's start.
struct SplineTravel
{
    double Distance = 0.0;
    float Speed = 0.0f;

    friend bool operator==(const SplineTravel&, const SplineTravel&) = default;
};

struct SplinePace
{
    float Speed = 0.0f;        // what it speeds up or slows down to, whichever way it goes
    float Acceleration = 0.0f; // both ways; zero or less is at once
    // What it counts on to stand still somewhere, the same as Acceleration or less. Less is for a curve whose metres are not
    // all as long, where it must do on the shortest of them.
    float Braking = 0.0f;
};

// One tick of `seconds` on the way to `stop`, on either side of it. It brakes in time to stand still there, and is exactly
// there when it does. Going the other way, or too fast to stop in time, it brakes first and then comes back.
[[nodiscard]] SplineTravel TravelTowards(const SplineTravel& from, const SplinePace& pace, double stop, double seconds);
// The same with nothing to brake for. The distance goes on past any end.
[[nodiscard]] SplineTravel TravelOn(const SplineTravel& from, const SplinePace& pace, bool backwards, double seconds);
// Whether it can stand still within `metres`.
[[nodiscard]] bool CanStopWithin(const SplineTravel& from, const SplinePace& pace, double metres);
