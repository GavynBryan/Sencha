#pragma once

// How far along a curve something is, in metres, and how fast it goes there.
struct SplineTravel
{
    double Distance = 0.0;
    float Speed = 0.0f; // never below zero
    bool Backwards = false;

    friend bool operator==(const SplineTravel&, const SplineTravel&) = default;
};

struct SplinePace
{
    float Speed = 0.0f;        // what it speeds up or slows down to
    float Acceleration = 0.0f; // both ways; zero or less is at once
};

// One tick of `seconds` on the way to `stop`, which lies the way it goes. It brakes in time to stand still there, and is
// exactly there when it does.
[[nodiscard]] SplineTravel TravelTowards(const SplineTravel& from, const SplinePace& pace, double stop, double seconds);
// The same with nothing ahead to brake for. The distance goes on past any end.
[[nodiscard]] SplineTravel TravelOn(const SplineTravel& from, const SplinePace& pace, double seconds);
