#include <spline/SplineJourney.h>

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

// Where something on a curve waits, turns and arrives.

namespace
{
constexpr double kTick = 1.0 / 60.0;
constexpr SplinePace kPace{ .Speed = 2.0f, .Acceleration = 3.0f, .Braking = 3.0f };

struct Trip
{
    SplineRoute Route;
    std::vector<SplineStopPlace> Stops;
    SplineJourney Now;
    std::string Places; // a letter for each arrival: the stop's, or '|' at an end
    int Jumps = 0;

    Trip(double length, std::vector<SplineStopPlace> stops, SplineEnd atEnd = SplineEnd::TurnBack, bool closed = false)
        : Route{ .Length = length, .Closed = closed, .AtEnd = atEnd, .Stops = {} }
        , Stops(std::move(stops))
    {
        Route.Stops = Stops;
    }

    void Note(const SplineJourneyStep& step)
    {
        const double moved = step.Now.Travel.Distance - Now.Travel.Distance;
        if (!step.Jumped && !Route.Closed)
        {
            EXPECT_LE(std::abs(moved), kPace.Speed * kTick + 1e-5);
        }
        EXPECT_LE(std::abs(step.Now.Travel.Speed - Now.Travel.Speed), kPace.Acceleration * kTick * 2.0 + 1e-3);
        EXPECT_GE(step.Now.Travel.Distance, 0.0);
        EXPECT_LE(step.Now.Travel.Distance, Route.Length);
        Now = step.Now;
        Jumps += step.Jumped ? 1 : 0;
        if (step.Arrived)
            Places += step.Stop ? static_cast<char>('a' + *step.Stop) : '|';
    }

    void Run(double seconds, const SplinePace& pace = kPace)
    {
        for (double at = 0.0; at < seconds; at += kTick)
            Note(TravelRoute(Route, Now, pace, kTick));
    }

    // Seconds until it is there.
    double Send(std::size_t stop)
    {
        const std::size_t arrivals = Places.size();
        double seconds = 0.0;
        for (; Places.size() == arrivals && seconds < 100.0; seconds += kTick)
            Note(TravelToStop(Route, Now, kPace, stop, kTick));
        EXPECT_EQ(Now.Travel, SplineTravel{ .Distance = Stops[stop].Distance });
        return seconds;
    }
};
} // namespace

TEST(SplineJourney, ItWaitsAtEachStopThatAsksAndTurnsAtTheEnds)
{
    Trip trip(10.0, { { .Distance = 7.0, .Wait = 1.0f }, { .Distance = 3.0, .Wait = 0.5f }, { .Distance = 5.0 } });
    trip.Run(20.0);
    EXPECT_EQ(trip.Places.substr(0, 7), "ba|ab|b") << "the one that asks for no wait is passed by";
}

TEST(SplineJourney, AStopAtAnEndIsWaitedAtOnceAndNamed)
{
    Trip there(10.0, { { .Distance = 10.0, .Wait = 2.0f }, { .Distance = 0.0 } });
    there.Run(6.5);
    EXPECT_EQ(there.Places, "a");
    EXPECT_EQ(there.Now.Travel.Distance, 10.0);
    there.Run(7.0);
    EXPECT_EQ(there.Places, "ab") << "an end is always an arrival";

    Trip stays(10.0, { { .Distance = 9.9995, .Wait = 0.5f } }, SplineEnd::Stop);
    stays.Run(60.0);
    EXPECT_EQ(stays.Places, "a");
}

TEST(SplineJourney, RoundAClosedCurveEachStopIsReachedOnceEachTime)
{
    for (const bool backwards : { false, true })
        for (const double first : { 0.0, 4.0, 12.0 })
        {
            SCOPED_TRACE(testing::Message() << first << (backwards ? " backwards" : ""));
            Trip trip(12.0, { { .Distance = first, .Wait = 0.5f }, { .Distance = 9.0, .Wait = 0.5f } }, SplineEnd::Stop, true);
            trip.Now.Backwards = backwards;
            trip.Now.Travel.Distance = 6.0;
            trip.Run(40.0);
            ASSERT_GE(trip.Places.size(), 6u);
            for (std::size_t i = 1; i < trip.Places.size(); ++i)
                EXPECT_NE(trip.Places[i], trip.Places[i - 1]);
            EXPECT_EQ(trip.Jumps, 0);
        }
}

TEST(SplineJourney, StartingAgainItTravelsFromEndToEndAndWaitsAtBoth)
{
    for (const bool backwards : { false, true })
    {
        Trip trip(6.0, { { .Distance = 0.0, .Wait = 0.5f }, { .Distance = 6.0, .Wait = 0.5f } }, SplineEnd::StartAgain);
        trip.Now = { .Travel = { .Distance = backwards ? 6.0 : 0.0 }, .Backwards = backwards };
        trip.Run(3.0);
        EXPECT_EQ(trip.Places, "");
        trip.Run(17.0);
        EXPECT_EQ(trip.Places, backwards ? "abababab" : "babababa") << "3.7 s on the way and a second of waiting";
        EXPECT_EQ(trip.Jumps, 4);
    }

    Trip through(6.0, { { .Distance = 1.0, .Wait = 0.5f } }, SplineEnd::StartAgain);
    through.Now.Travel.Distance = 2.0;
    through.Run(4.0);
    EXPECT_EQ(through.Places, "a") << "braked for across the jump";
}

TEST(SplineJourney, SentToAStopItPassesTheOthersAndTurnsRoundIfItHasTo)
{
    Trip trip(20.0, { { .Distance = 2.0, .Wait = 9.0f }, { .Distance = 10.0, .Wait = 9.0f }, { .Distance = 18.0, .Wait = 9.0f } });
    EXPECT_NEAR(trip.Send(2), 18.0 / 2.0 + 2.0 / 3.0, 0.2);
    for (int tick = 0; tick < 60; ++tick)
        trip.Note(TravelToStop(trip.Route, trip.Now, kPace, 0, kTick));
    trip.Send(2);
    EXPECT_EQ(trip.Places, "cc") << "called back on its way to another";
    EXPECT_LT(trip.Send(2), 2.0 * kTick) << "where it stands already it arrives at once";
    EXPECT_FALSE(trip.Now.Backwards);
}

TEST(SplineJourney, SentRoundAClosedCurveItGoesOnTheWayItWent)
{
    Trip trip(20.0, { { .Distance = 2.0 }, { .Distance = 19.0 } }, SplineEnd::Stop, true);
    trip.Now.Travel.Distance = 18.0;
    EXPECT_LT(trip.Send(0), 3.5);
    trip.Send(1);
    trip.Now.Backwards = true;
    EXPECT_GT(trip.Send(0), 8.0);

    trip.Now = { .Travel = { .Distance = 18.9, .Speed = 2.0f } };
    EXPECT_GT(trip.Send(1), 9.0) << "too near to brake for, so once more round";
}

TEST(SplineJourney, StandingStillItNeitherWaitsNorArrives)
{
    Trip trip(10.0, { { .Distance = 0.0, .Wait = 1.0f } });
    trip.Now.WaitLeft = 1.0f;
    trip.Run(3.0, { .Speed = 0.0f, .Acceleration = 3.0f, .Braking = 3.0f });
    EXPECT_EQ(trip.Places, "");
    EXPECT_EQ(trip.Now.WaitLeft, 1.0f);
    EXPECT_EQ(trip.Now.Travel, SplineTravel{});
}
