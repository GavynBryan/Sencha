#include "ConvergenceRig.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>

//=============================================================================
// Whether the authority runs a client's input on the ticks the client ran it on.
//
// Two whole machines over a link that delays and loses, and the corrections a
// player would feel while moving. Where the machines are once everything has
// stopped says nothing about it: they agree by then however wrong the timing
// was (docs/plans/networking.md, section 7.3).
//=============================================================================

namespace
{
using namespace convergence;

constexpr int kSettleSteps = 300;

void BuildFloor(PhysicsWorld& physics)
{
    BodyDesc floor;
    floor.Shape = CollisionShape::MakeBox(Vec3d(500.0f, 0.5f, 500.0f));
    floor.Layer = CollisionLayer::Static;
    (void)physics.AddBody(floor);
}

// A hundred milliseconds there and back, a tick more or less, and one datagram
// in fifty lost.
NetImpairment Ordinary(std::uint64_t seed)
{
    return { .LossPercent = 2, .LatencySteps = 3, .JitterSteps = 1, .Seed = seed };
}

struct Felt
{
    std::uint64_t Resets = 0;
    float Worst = 0.0f;
    std::uint64_t Filled = 0;
};

class InputTiming : public ::testing::TestWithParam<std::uint64_t>
{
protected:
    ConvergenceRig Rig{ Ordinary(GetParam()), BuildFloor };

    void SetUp() override
    {
        ASSERT_TRUE(Rig.Join(600)) << "the session never formed";
        Play(kSettleSteps, [](int) { return ScriptTick{}; });
        ASSERT_TRUE(Rig.ClientPawn.IsValid()) << "the pawn was never adopted";
    }

    // What the player felt of `steps` steps of `script`.
    Felt Play(int steps, const std::function<ScriptTick(int)>& script)
    {
        const std::uint64_t resets = Rig.Prediction.FeltResets();
        const NetPeerCommandBuffer* input = Rig.HostCommands.Peer(Rig.Client.Session.LocalPeerId());
        const std::uint64_t filled = input != nullptr ? input->FilledTicks() : 0;
        Felt felt;
        for (int step = 0; step < steps; ++step)
        {
            Rig.Advance(script(step));
            felt.Worst = std::max(felt.Worst, Rig.Prediction.LastResetMeters());
        }
        felt.Resets = Rig.Prediction.FeltResets() - resets;
        felt.Filled = Rig.Input().FilledTicks() - filled;
        return felt;
    }

    static ScriptTick Forward(int) { return { .Forward = 1.0f }; }
};

INSTANTIATE_TEST_SUITE_P(Links, InputTiming, ::testing::Range<std::uint64_t>(1, 9));
} // namespace

TEST_P(InputTiming, AWalkingPlayerIsNotCorrected)
{
    (void)Play(60, Forward);
    const Felt felt = Play(600, Forward);
    EXPECT_EQ(felt.Resets, 0u) << "worst " << felt.Worst << " m";
    EXPECT_GT(Rig.Client.Link.Dropped(), 0u);
    EXPECT_GT(Rig.Host.Link.Delayed(), 0u);
}

// Every tick differs from the one before, so any run on the wrong tick shows.
TEST_P(InputTiming, ATurningPlayerIsNotCorrected)
{
    const auto weave = [](int step) {
        return ScriptTick{ .Forward = 1.0f, .Yaw = std::sin(0.1f * static_cast<float>(step)) };
    };
    const Felt felt = Play(600, weave);
    EXPECT_EQ(felt.Resets, 0u) << "worst " << felt.Worst << " m";
}

TEST_P(InputTiming, APlayerWhoStopsAndStartsIsNotCorrected)
{
    const Felt felt = Play(600, [](int step) { return ScriptTick{ .Forward = step / 20 % 2 == 0 ? 1.0f : 0.0f }; });
    EXPECT_EQ(felt.Resets, 0u) << "worst " << felt.Worst << " m";
}

TEST_P(InputTiming, AClientOfTwentyFramesASecondIsNotCorrected)
{
    Rig.StepsPerClientFrame = 3;
    (void)Play(kSettleSteps, Forward);
    const Felt felt = Play(600, Forward);
    EXPECT_EQ(felt.Resets, 0u);
    // Each datagram lost is three ticks of input, so a few go missing; most must not.
    EXPECT_LT(felt.Filled, 600u / 10);
}

// Far more than two machines' crystals are apart, so that a minute shows it.
TEST_P(InputTiming, AFastClockDoesNotCreepAhead)
{
    Rig.ClientClockRate = 1.002;
    (void)Play(3600, Forward);
    EXPECT_LE(Rig.Input().LeastLead().value(), Rig.Clock.GetWantedLead() + NetClientClock::kLeadTolerance + 1);
    EXPECT_EQ(Play(600, Forward).Resets, 0u);
}

TEST_P(InputTiming, ASlowClockDoesNotFallBehind)
{
    Rig.ClientClockRate = 0.998;
    (void)Play(3600, Forward);
    EXPECT_GE(Rig.Input().LeastLead().value(), 0);
    EXPECT_EQ(Play(600, Forward).Resets, 0u);
}

TEST_P(InputTiming, AClientThatStalledIsBackInStep)
{
    Rig.ClientStallSteps = 60;
    (void)Play(60 + 240, Forward);
    EXPECT_EQ(Play(600, Forward).Resets, 0u);
}

// The client has gone on for a second that the authority did not run, and waits.
TEST_P(InputTiming, AnAuthorityThatStalledIsWaitedFor)
{
    Rig.HostStallSteps = 60;
    (void)Play(60 + 10, Forward);
    EXPECT_DOUBLE_EQ(Rig.Clock.Pace(), 0.0) << "a round trip after the authority came back";
    (void)Play(120, Forward);
    EXPECT_EQ(Play(600, Forward).Resets, 0u);
    EXPECT_LT(Rig.Input().LeastLead().value(), static_cast<std::int64_t>(NetPeerCommandBuffer::kCapacity));
}

// The clock must settle, not swing: a pace that keeps changing is a lead that is
// sometimes too short.
TEST_P(InputTiming, ThePaceSettles)
{
    int changes = 0;
    double pace = Rig.Clock.Pace();
    (void)Play(1800, [&](int) {
        changes += Rig.Clock.Pace() != pace ? 1 : 0;
        pace = Rig.Clock.Pace();
        return ScriptTick{ .Forward = 1.0f };
    });
    EXPECT_LE(changes, 6) << "in half a minute";
}
