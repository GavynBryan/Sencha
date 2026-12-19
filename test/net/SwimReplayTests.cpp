// Replaying ticks that cross a fluid's surface, or stay under it, reaches where the live ticks did.

#include "../support/ShadowPawn.h"
#include "../support/SwimScene.h"

#include <net/ClientPrediction.h>
#include <prediction/PawnStateReplay.h>

#include <gtest/gtest.h>

#include <cstdint>

namespace
{
constexpr std::uint64_t kFirstTick = 1000;
constexpr std::size_t kTicks = PawnCommandRing::kDepth - 4;

// Down for the first half and back up for the rest, while going ahead.
PawnCommandTick Dive(std::size_t index)
{
    PawnCommandTick record;
    record.Tick = kFirstTick + index;
    record.Intent.WishDir = Vec3d(0.0f, 0.0f, -1.0f);
    record.Intent.WishRise = index < kTicks / 2 ? -0.8f : 0.8f;
    return record;
}

struct Outcome
{
    Vec3d Client;
    Vec3d Authority;
    bool ClientSwam;
    bool AuthoritySwam;
};

// Both machines live the same ticks from where each stands. Then the client is told where the
// authority stood before the first, and runs them all again from there.
Outcome Correct(const Vec3d& clientFeet, const Vec3d& authorityFeet, int settle)
{
    SwimScene client;
    SwimScene authority;
    for (SwimScene* scene : { &client, &authority })
    {
        (void)scene->Pool(10.0f);
        (void)scene->Character(scene == &client ? clientFeet : authorityFeet);
        scene->Tick({}, settle);
    }

    ClientPrediction prediction;
    prediction.Bind(client.Layout);
    prediction.SetPredicted(client.Pawn);
    ShadowPawn(prediction, authority.Layout, authority.Reader(), authority.Pawn);
    for (std::size_t index = 0; index < kTicks; ++index)
    {
        prediction.Commands().Push(Dive(index));
        client.Tick(Dive(index).Intent);
        authority.Tick(Dive(index).Intent);
    }

    PawnReplayRequest request;
    request.Entities = &client.Entities;
    request.Schema = &client.Schema;
    request.Prediction = &prediction;
    request.Movers = &client.Movers();
    request.AckTick = kFirstTick - 1;
    request.FixedDeltaSeconds = SwimScene::kDt;
    EXPECT_EQ(ReplayPawnState(request).TicksReplayed, kTicks);
    return { client.Feet(), authority.Feet(), client.Swimming(), authority.Swimming() };
}
} // namespace

TEST(SwimReplay, TicksThatCrossTheSurfaceGoWhereTheLiveOnesWent)
{
    const Outcome outcome = Correct(Vec3d(0.0f, 0.3f, 0.0f), Vec3d(0.0f, 0.3f, 0.0f), 1);
    EXPECT_EQ(outcome.Client, outcome.Authority);
    EXPECT_TRUE(outcome.ClientSwam);
    EXPECT_LT(outcome.Client.Y, -0.5f) << "the run has to cross the surface";
}

TEST(SwimReplay, TicksSpentSwimmingGoWhereTheLiveOnesWent)
{
    const Outcome outcome = Correct(Vec3d(0.0f, -5.0f, 0.0f), Vec3d(0.0f, -5.0f, 0.0f), 30);
    EXPECT_EQ(outcome.Client, outcome.Authority);
    EXPECT_TRUE(outcome.ClientSwam);
}

TEST(SwimReplay, ACorrectionFromOneSideOfTheSurfaceToTheOtherIsSteppedUnderItsOwnRules)
{
    const Vec3d over(0.0f, 4.0f, 0.0f);
    const Vec3d under(0.0f, -4.0f, 0.0f);
    for (const bool into : { true, false })
    {
        SCOPED_TRACE(into);
        const Outcome outcome = Correct(into ? over : under, into ? under : over, 10);
        EXPECT_EQ(outcome.Client, outcome.Authority);
        EXPECT_EQ(outcome.ClientSwam, outcome.AuthoritySwam);
    }
}
