#include <spline/SplineTravel.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

// How something on a curve gains speed, brakes, and is exactly where it was to stop.

namespace
{
constexpr double kTick = 1.0 / 60.0;
} // namespace

TEST(SplineTravel, ItReachesItsSpeedBrakesInTimeAndStopsExactlyThere)
{
    for (const double stop : { 0.02, 0.7, 3.0, 40.0, 5000.0 })
        for (const float speed : { 0.5f, 2.0f, 30.0f })
            for (const float acceleration : { 0.0f, 1.0f, 9.0f })
            {
                SCOPED_TRACE(testing::Message() << stop << " m at " << speed << " m/s and " << acceleration);
                const SplinePace pace{ .Speed = speed, .Acceleration = acceleration, .Braking = acceleration };
                SplineTravel now;
                float fastest = 0.0f;
                int ticks = 0;
                while (now.Distance != stop && ++ticks < 1'000'000)
                {
                    const SplineTravel next = TravelTowards(now, pace, stop, kTick);
                    ASSERT_GE(next.Distance, now.Distance);
                    ASSERT_LE(next.Distance, stop);
                    if (acceleration > 0.0f)
                    {
                        ASSERT_LE(next.Speed - now.Speed, acceleration * kTick + 1e-4);
                        ASSERT_LE(now.Speed - next.Speed, acceleration * kTick * 1.5 + 1e-3) << "at " << now.Distance;
                    }
                    fastest = std::max(fastest, next.Speed);
                    now = next;
                }
                EXPECT_EQ(now.Distance, stop);
                EXPECT_EQ(now.Speed, 0.0f);
                EXPECT_LE(fastest, speed);
                EXPECT_LE(ticks, 60.0 * (stop / speed + (acceleration > 0.0f ? 2.0 * speed / acceleration : 0.0)) + 200.0);
            }
}

TEST(SplineTravel, ItIsTheSameTheOtherWay)
{
    const SplinePace pace{ .Speed = 3.0f, .Acceleration = 2.0f, .Braking = 2.0f };
    SplineTravel there;
    SplineTravel back{ .Distance = 10.0 };
    for (int tick = 0; tick < 400; ++tick)
    {
        there = TravelTowards(there, pace, 10.0, kTick);
        back = TravelTowards(back, pace, 0.0, kTick);
        ASSERT_NEAR(there.Distance, 10.0 - back.Distance, 1e-9);
        ASSERT_EQ(there.Speed, -back.Speed);
    }
    EXPECT_EQ(back.Distance, 0.0);
}

TEST(SplineTravel, ToldToStandStillItBrakesAndStays)
{
    SplineTravel now{ .Distance = 1.0, .Speed = 2.0f };
    for (int tick = 0; tick < 120; ++tick)
        now = TravelOn(now, { .Speed = 0.0f, .Acceleration = 2.0f, .Braking = 2.0f }, false, kTick);
    EXPECT_EQ(now.Speed, 0.0f);
    EXPECT_NEAR(now.Distance, 2.0, 0.05) << "a second of braking from 2 m/s";
}

TEST(SplineTravel, GoingTheOtherWayOrTooFastToStopItBrakesAndComesBack)
{
    const SplinePace pace{ .Speed = 3.0f, .Acceleration = 2.0f, .Braking = 2.0f };
    for (const SplineTravel from : { SplineTravel{ .Distance = 5.0, .Speed = -3.0f }, SplineTravel{ .Distance = 9.5, .Speed = 3.0f } })
    {
        SplineTravel now = from;
        float speed = from.Speed;
        int ticks = 0;
        while (now != SplineTravel{ .Distance = 10.0 } && ++ticks < 600)
        {
            now = TravelTowards(now, pace, 10.0, kTick);
            ASSERT_LE(std::abs(now.Speed - speed), pace.Acceleration * kTick * 1.5 + 1e-3) << "at " << now.Distance;
            speed = now.Speed;
        }
        EXPECT_EQ(now.Distance, 10.0);
    }
}
