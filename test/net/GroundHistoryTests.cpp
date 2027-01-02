#include "../support/ShadowPawn.h"
#include "ConvergenceRig.h"

#include <gtest/gtest.h>

#include <movement/CharacterTickStep.h>
#include <prediction/GroundHistory.h>
#include <prediction/PawnStateReplay.h>
#include <time/ActorTimeLeases.h>
#include <time/ActorTimeSystem.h>

using convergence::kDt;
using convergence::SimWorld;

namespace
{
GroundHistory::Tick StoodOn(std::uint64_t tick, EntityId character, std::uint32_t serial = 0)
{
    return { .Character = character, .Number = tick, .CharacterSerial = serial, .Stood = true };
}
} // namespace

TEST(GroundHistory, TheLagIsKeptForOneCharacterUntilItLandsOrGoesThroughALink)
{
    constexpr EntityId kPawn{ .Index = 3, .Generation = 1 };
    constexpr EntityId kNextPawn{ .Index = 3, .Generation = 2 };
    const Vec3d lag(0.0f, 0.0f, 1.0f);
    GroundHistory history;
    EXPECT_EQ(history.LagOn(StoodOn(0, kPawn)), Vec3d::Zero());
    history.KeepLag(lag, StoodOn(1000, kPawn, 4));
    EXPECT_EQ(history.LagOn(StoodOn(1000, kPawn, 4)), lag);
    EXPECT_EQ(history.LagOn(StoodOn(1000 + GroundHistory::kLongJump, kPawn, 4)), lag);
    EXPECT_EQ(history.LagOn(StoodOn(1001 + GroundHistory::kLongJump, kPawn, 4)), Vec3d::Zero());
    EXPECT_EQ(history.LagOn(StoodOn(10, kPawn, 4)), Vec3d::Zero()) << "a host that started over counts from the start";
    EXPECT_EQ(history.LagOn(StoodOn(1001, kPawn, 5)), Vec3d::Zero()) << "it went through a link";
    EXPECT_EQ(history.LagOn(StoodOn(1001, kNextPawn, 4)), Vec3d::Zero()) << "it died and came back";
    history.ForgetLag();
    EXPECT_EQ(history.LagOn(StoodOn(1001, kPawn, 4)), Vec3d::Zero());
}

TEST(GroundHistory, KeepsWhatMovesWithinItsReachForItsLastTicks)
{
    SimWorld machine([](PhysicsWorld& physics) {
        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(20.0f, 0.5f, 20.0f));
        floor.Position = Vec3d(0.0f, -0.5f, 0.0f);
        floor.Layer = CollisionLayer::Static;
        (void)physics.AddBody(floor);
    });
    const EntityId pawn = machine.Entities.CreateEntity();
    machine.Entities.AddComponent<LocalTransform>(pawn, LocalTransform{});
    const auto addSlab = [&](float away) {
        const EntityId slab = machine.Entities.CreateEntity();
        const Vec3d centre(away + 3.0f, 0.0f, 0.0f); // half as wide as a slab
        machine.Entities.AddComponent<LocalTransform>(
            slab, LocalTransform{ Transform3f{ centre, Quatf::Identity(), Vec3d::One() } });
        machine.AddGround(slab);
        return slab;
    };
    const EntityId near = addSlab(GroundHistory::kReach - 0.1f);
    addSlab(GroundHistory::kReach + 0.1f);
    machine.TickBodies();

    GroundHistory history;
    history.Record(machine.Entities, machine.Physics, pawn, 7);
    const GroundHistory::Tick* kept = history.Find(pawn, 7);
    ASSERT_NE(kept, nullptr);
    ASSERT_EQ(kept->Bodies.size(), 1u);
    EXPECT_EQ(kept->Bodies.front().Entity, near);

    history.Record(machine.Entities, machine.Physics, pawn, 7 + GroundHistory::kTicks);
    EXPECT_EQ(history.Find(pawn, 7), nullptr);
}

// Its character step comes before the physics of its tick, which then moves the ground.
TEST(GroundHistory, ASlowedRiderIsReplayedOnTheGroundItsLiveTicksMet)
{
    constexpr float kRise = 0.05f; // metres a tick
    constexpr std::uint64_t kAcknowledged = 20;
    SimWorld machine([](PhysicsWorld&) {});
    const auto addAt = [&](const Vec3d& place) {
        const EntityId entity = machine.Entities.CreateEntity();
        machine.Entities.AddComponent<LocalTransform>(
            entity, LocalTransform{ Transform3f{ place, Quatf::Identity(), Vec3d::One() } });
        return entity;
    };
    const EntityId lift = addAt(Vec3d::Zero());
    machine.AddGround(lift);
    const EntityId pawn = addAt(Vec3d(0.0f, 1.2f, 0.0f));
    machine.AddBody(pawn);
    machine.Entities.AddComponent<ActorTimeLeases>(pawn, ActorTimeLeases{});
    ASSERT_TRUE(AcquireActorTimeLease(*machine.Entities.TryGet<ActorTimeLeases>(pawn), { .Entity = pawn, .Key = 1 },
                                      kActorTimeOne / 2, 1));
    ClientPrediction prediction;
    prediction.Bind(machine.Layout);
    prediction.SetPredicted(pawn);

    GroundHistory history;
    for (std::uint64_t tick = 1; tick <= 2 * kAcknowledged; ++tick)
    {
        AdvanceActorTime(machine.Entities, tick);
        StepScaledCharacterTick(machine.Entities, &machine.Movers, pawn, {}, tick, kDt,
                                ActorScaleOnTick(machine.Entities, pawn, tick));
        machine.Entities.TryGet<LocalTransform>(lift)->Value.Position.Y += kRise;
        machine.TickBodies();
        history.Record(machine.Entities, machine.Physics, pawn, tick);
        PawnCommandTick command;
        command.Tick = tick;
        prediction.Commands().Push(command);
        if (tick == kAcknowledged)
            ShadowPawn(prediction, machine.Layout, machine.Entities, pawn);
    }
    const Vec3d live = machine.PositionOf(pawn);
    ASSERT_GT(live.Y, machine.PositionOf(lift).Y + 1.0f) << "it fell off the lift";

    PawnReplayRequest request;
    request.Entities = &machine.Entities;
    request.Schema = &machine.Schema;
    request.Prediction = &prediction;
    request.Movers = &machine.Movers;
    request.Ground = { .Physics = &machine.Physics, .History = &history };
    request.AckTick = kAcknowledged;
    request.FixedDeltaSeconds = kDt;
    EXPECT_EQ(ReplayPawnState(request).TicksReplayed, kAcknowledged);
    EXPECT_NEAR(machine.PositionOf(pawn).Y, live.Y, 0.005f);
}
