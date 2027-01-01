#include <gtest/gtest.h>

#include <net/NetClientClock.h>
#include <net/NetPlayerCommand.h>

namespace
{
constexpr double kTick = 1.0 / 60.0;
constexpr std::uint64_t kSixTicks = 100'000; // microseconds

NetClientClock JoinedAt(std::uint64_t authorityTick, std::uint64_t localTick)
{
    NetClientClock clock;
    clock.Join(authorityTick, localTick, kSixTicks, kTick);
    return clock;
}
} // namespace

TEST(NetClientClock, KnowsNothingBeforeItJoins)
{
    const NetClientClock clock;
    EXPECT_FALSE(clock.HasJoined());
    EXPECT_DOUBLE_EQ(clock.Pace(), 1.0);
}

// The authority's word is half a round trip old, and the answer takes the other half.
TEST(NetClientClock, CommandsARoundTripAheadOfWhatItHears)
{
    const NetClientClock clock = JoinedAt(1000, 400);
    EXPECT_EQ(clock.ArrivingTickAt(400), 1000u);
    EXPECT_EQ(clock.CommandTickAt(400), 1000u + 6u + static_cast<std::uint64_t>(clock.GetWantedLead()));
}

TEST(NetClientClock, EitherMachineMayHaveStartedFirst)
{
    EXPECT_EQ(JoinedAt(10, 5000).ArrivingTickAt(5001), 11u);
    EXPECT_EQ(JoinedAt(10, 5000).ArrivingTickAt(3), 0u) << "there is no tick before zero";
}

// Whatever arrives and whenever: a name used twice is input thrown away, and one
// left out is a tick the authority has to fill in.
TEST(NetClientClock, CommandedTicksCountUpByOneThroughJitter)
{
    NetClientClock clock = JoinedAt(1000, 400);
    std::uint64_t last = clock.CommandTickAt(400);
    for (std::uint64_t local = 401; local < 1000; ++local)
    {
        const std::uint64_t authority = 600 + local - (local * 7 % 4);
        clock.Heard(authority, local);
        clock.Steer(static_cast<std::int64_t>(local % 5) - 1, authority, local);
        const std::uint64_t now = clock.CommandTickAt(local);
        ASSERT_EQ(now, last + 1);
        last = now;
    }
}

TEST(NetClientClock, WhatArrivesIsFollowedATickAtATime)
{
    NetClientClock clock = JoinedAt(1000, 400);
    clock.Heard(1004, 401);
    EXPECT_EQ(clock.ArrivalOffset(), 601);
    clock.Heard(5000, 402);
    EXPECT_EQ(clock.ArrivalOffset(), 5000 - 402) << "but not through a stall";
}

TEST(NetClientClock, RunsFasterWhenLateAndSlowerWhenEarly)
{
    NetClientClock clock = JoinedAt(1000, 400);
    clock.SetWantedLead(2);
    const auto paceAt = [&](std::int64_t lead) {
        clock.Steer(lead, 1000, 400);
        return clock.Pace();
    };
    EXPECT_GT(paceAt(1), 1.0);
    EXPECT_DOUBLE_EQ(paceAt(2), 1.0);
    EXPECT_DOUBLE_EQ(paceAt(2 + NetClientClock::kLeadTolerance), 1.0);
    EXPECT_LT(paceAt(3 + NetClientClock::kLeadTolerance), 1.0);
}

TEST(NetClientClock, CatchesUpAtOnceAfterAStallAndOnlyOnce)
{
    NetClientClock clock = JoinedAt(1000, 400);
    const std::uint64_t before = clock.CommandTickAt(400);
    clock.Steer(-60, 1000, 400);
    EXPECT_EQ(clock.CommandTickAt(400), before + 61);
    EXPECT_DOUBLE_EQ(clock.Pace(), 1.0);

    // The report still looks back at input from before.
    clock.Steer(-60, 1010, 410);
    EXPECT_EQ(clock.CommandTickAt(410), before + 71);
}

// A second went by here that the authority did not run. No tick is named twice,
// so they wait until it has.
TEST(NetClientClock, WaitsForAnAuthorityThatStalled)
{
    NetClientClock clock = JoinedAt(1000, 400);
    const std::uint64_t before = clock.CommandTickAt(460);
    clock.Heard(1000, 460);
    clock.Steer(61, 1000, 460);
    EXPECT_DOUBLE_EQ(clock.Pace(), 0.0);
    clock.Heard(1059, 460);
    EXPECT_DOUBLE_EQ(clock.Pace(), 0.0);
    clock.Heard(1060, 460);
    EXPECT_DOUBLE_EQ(clock.Pace(), 1.0);
    EXPECT_EQ(clock.CommandTickAt(460), before);
}

TEST(NetClientClock, TheWantedLeadOutlivesTheSession)
{
    NetClientClock clock = JoinedAt(1000, 400);
    clock.SetWantedLead(3);
    clock.Reset();
    EXPECT_FALSE(clock.HasJoined());
    EXPECT_EQ(clock.GetWantedLead(), 3);
}
