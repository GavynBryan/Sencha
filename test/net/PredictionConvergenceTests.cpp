#include "ConvergenceRig.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

//=============================================================================
// The incident, as a test.
//
// A live session on a map with corners came apart: the authority had the pawn
// wedged against geometry while its own machine had it running down a hallway,
// and nothing ever pulled the two back together. Four defects stacked up to
// cause that, each fixed and pinned separately -- this is the test for the sum,
// because the sum is what players experience.
//
// Two complete machines, each with its own world, physics, movement systems,
// and character motor. A real session between them over a link that loses,
// delays, and reorders. The client presses into the wall for seconds at a time,
// exactly the shape that used to diverge without bound. The claim under test:
// however bad the link, the two machines' answers for the pawn are pulled back
// together faster than they drift apart, and when the input stops they agree.
//=============================================================================

namespace
{
    using namespace convergence;

    // A floor and the wall the pawn is driven into. The wall is the incident:
    // approximate reconciliation agrees with the real thing on open ground and
    // falls apart against geometry that stops one machine and not the other.
    void BuildLevel(PhysicsWorld& physics)
    {
        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
        floor.Motion = BodyMotion::Static;
        floor.Layer = CollisionLayer::Static;
        (void)physics.AddBody(floor);

        BodyDesc wall;
        wall.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 4.0f, 12.0f));
        wall.Motion = BodyMotion::Static;
        wall.Layer = CollisionLayer::Static;
        wall.Position = Vec3d(4.0f, 2.0f, 0.0f);
        (void)physics.AddBody(wall);
    }

    NetImpairment BadConnection()
    {
        NetImpairment impairment;
        impairment.LossPercent = 10;
        impairment.ReorderPercent = 3;
        impairment.LatencySteps = 4;
        impairment.JitterSteps = 2;
        impairment.Seed = 20260808;
        return impairment;
    }
}

// The incident. Press into the wall through loss, delay, and jitter; keep
// pressing; turn along it; stop. On the old code the two machines drifted
// without bound because nothing that reached the mover, nothing that carried
// velocity, and nothing that shared a tick name ever pulled them together.
TEST(PredictionConvergence, AClientDrivenIntoGeometryConvergesUnderLoss)
{
    ConvergenceRig rig(BadConnection(), BuildLevel);
    ASSERT_TRUE(rig.Join(600)) << "the session never formed";

    // Settle onto the floor and let the clock name itself.
    for (int step = 0; step < 120; ++step)
        rig.Advance(ScriptTick{});
    ASSERT_TRUE(rig.ClientPawn.IsValid()) << "the pawn was never adopted";

    // Six seconds of exactly what broke it live: full forward into the wall,
    // then angling along it while still pressed against it.
    for (int step = 0; step < 360; ++step)
    {
        ScriptTick input;
        input.Forward = 1.0f;
        input.Yaw = step < 180 ? 0.0f : 0.3f + 0.001f * static_cast<float>(step);
        rig.Advance(input);
    }

    // Stop, and give the link time to deliver the last word both ways.
    for (int step = 0; step < 240; ++step)
        rig.Advance(ScriptTick{});

    EXPECT_LT(rig.Disagreement(), 1e-3f)
        << "the two machines settled " << rig.Disagreement()
        << " metres apart: the loop that pulls them together is not closing";

    EXPECT_GT(rig.Prediction.Reconciles(), 100u)
        << "reconciliation barely ran, so agreement here is coincidence";
    EXPECT_EQ(rig.Prediction.Snaps(), 0u)
        << "the pawn was moved outright on a link that never stalled past the "
           "ring, so the replay path was not actually exercised";

    // The impairment has to have happened, or this is the happy path again.
    EXPECT_GT(rig.Client.Link.Dropped(), 0u);
    EXPECT_GT(rig.Host.Link.Dropped(), 0u);
    EXPECT_GT(rig.Client.Link.Delayed(), 0u);
}

// The tuning a client predicts on has to be the tuning the authority simulates
// on, and nothing on the wire can carry it: a profile handle is a slot in one
// process's asset cache, so each machine names the content itself. When one
// side names it and the other does not, both simulations are individually
// correct and permanently disagree -- and reconciliation cannot fix it, because
// reconciliation is what carries the disagreement across.
//
// Everything above this runs on engine defaults on both machines, which is a
// state that agrees for the wrong reason: it cannot tell resolved tuning from
// unresolved tuning. This one authors tuning that differs from every default,
// resolves it separately on each machine, and asks both questions -- that the
// client really is running the authored numbers, and that the two still
// converge when it does.
TEST(PredictionConvergence, AuthoredTuningIsWhatReplayConsumes)
{
    ConvergenceRig rig(BadConnection(), BuildLevel);
    rig.AuthoredTuning = true;
    ASSERT_TRUE(rig.Join(600)) << "the session never formed";

    for (int step = 0; step < 120; ++step)
        rig.Advance(ScriptTick{});
    ASSERT_TRUE(rig.ClientPawn.IsValid()) << "the pawn was never adopted";

    // Both machines resolved the profile they were each given, rather than
    // falling back. This is the assertion the live defect would have failed:
    // the client held an invalid handle and resolved engine defaults while the
    // authority resolved the authored numbers.
    const ResolvedMovementTuning* clientTuning =
        rig.Mirror.Entities.TryGet<ResolvedMovementTuning>(rig.ClientPawn);
    ASSERT_NE(clientTuning, nullptr);
    EXPECT_FLOAT_EQ(clientTuning->Friction, kAuthoredFriction)
        << "the client is predicting on engine defaults while the authority "
           "runs authored tuning";
    EXPECT_FLOAT_EQ(clientTuning->Acceleration, kAuthoredAcceleration);

    const ResolvedMovementTuning* authorityTuning =
        rig.Authority.Entities.TryGet<ResolvedMovementTuning>(rig.AuthorityPawn);
    ASSERT_NE(authorityTuning, nullptr);
    EXPECT_FLOAT_EQ(authorityTuning->Friction, kAuthoredFriction);

    // And with both on the same numbers, the same drive that broke it live
    // still converges.
    for (int step = 0; step < 360; ++step)
    {
        ScriptTick input;
        input.Forward = 1.0f;
        input.Yaw = step < 180 ? 0.0f : 0.3f + 0.001f * static_cast<float>(step);
        rig.Advance(input);
    }
    for (int step = 0; step < 240; ++step)
        rig.Advance(ScriptTick{});

    EXPECT_LT(rig.Disagreement(), 1e-3f)
        << "the two machines settled " << rig.Disagreement()
        << " metres apart on identical authored tuning";
    EXPECT_GT(rig.Prediction.Reconciles(), 100u)
        << "reconciliation barely ran, so agreement here is coincidence";
    // Still the authored numbers after hundreds of reconciles: a restore that
    // stamped the component wholesale over a locally-named field would show up
    // here as tuning that reverted to defaults part way through.
    EXPECT_FLOAT_EQ(
        rig.Mirror.Entities.TryGet<ResolvedMovementTuning>(rig.ClientPawn)->Friction,
        kAuthoredFriction);
}

// One press, one jump -- through reconciles that re-run the ticks around it.
// The cooldown rides in the replayed state precisely so a re-run tick reaches
// the same verdict the live tick did, instead of jumping again or not at all.
TEST(PredictionConvergence, AJumpThroughReconcilesIsExactlyOneJump)
{
    ConvergenceRig rig(BadConnection(), BuildLevel);
    ASSERT_TRUE(rig.Join(600));

    for (int step = 0; step < 120; ++step)
        rig.Advance(ScriptTick{});
    ASSERT_TRUE(rig.ClientPawn.IsValid());

    // Resting height, so an excursion above it is unambiguous.
    const float restY =
        static_cast<float>(rig.Mirror.PositionOf(rig.ClientPawn).Y);

    std::vector<float> heights;
    for (int step = 0; step < 300; ++step)
    {
        ScriptTick input;
        input.Forward = 0.6f;
        input.Jump = step == 60;
        rig.Advance(input);
        heights.push_back(
            static_cast<float>(rig.Mirror.PositionOf(rig.ClientPawn).Y));
    }

    // Contiguous airborne stretches, each one a jump the player saw.
    int episodes = 0;
    bool airborne = false;
    for (const float y : heights)
    {
        const bool up = y > restY + 0.3f;
        if (up && !airborne)
            ++episodes;
        airborne = up;
    }

    EXPECT_EQ(episodes, 1)
        << episodes << " airborne stretches from one press: zero is a jump "
           "eaten by reconciliation, more than one is a replayed tick jumping "
           "again";
}

// Prediction off is the same loop minus the re-running: the pawn lands where
// the authority put it, a round trip late. It has to converge too -- this mode
// was previously broken by the same dead gate, with the authority's word landing
// on the transform and the mover sweeping it away every tick.
TEST(PredictionConvergence, PredictionOffStillConverges)
{
    ConvergenceRig rig(BadConnection(), BuildLevel);
    rig.ReplayEnabled = false;
    ASSERT_TRUE(rig.Join(600));

    for (int step = 0; step < 120; ++step)
        rig.Advance(ScriptTick{});
    ASSERT_TRUE(rig.ClientPawn.IsValid());

    for (int step = 0; step < 240; ++step)
    {
        ScriptTick input;
        input.Forward = 1.0f;
        rig.Advance(input);
    }
    for (int step = 0; step < 240; ++step)
        rig.Advance(ScriptTick{});

    EXPECT_LT(rig.Disagreement(), 1e-3f)
        << "input-delay mode settled " << rig.Disagreement()
        << " metres apart, so the restore is not actually reaching the mover";
}

namespace
{
// Both stand still while the pawn lands on them, and then set off gently.
Transform3f LiftAt(double seconds)
{
    seconds = std::max(seconds - 2.0, 0.0);
    const float rise = 3.0f * static_cast<float>(1.0 - std::cos(seconds * 0.8));
    return Transform3f{ Vec3d(0.0f, rise, 0.0f), Quatf::Identity(), Vec3d::One() };
}

Transform3f TramAt(double seconds)
{
    seconds = std::max(seconds - 2.0, 0.0);
    return Transform3f{ Vec3d(0.0f, 0.0f, static_cast<float>(-0.6 * (seconds - 1.0 + std::exp(-seconds)))), Quatf::Identity(),
                        Vec3d::One() };
}

Transform3f TurningTramAt(double seconds)
{
    Transform3f pose = TramAt(seconds);
    pose.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), static_cast<float>(std::max(seconds - 2.0, 0.0)));
    return pose;
}

struct RideResult
{
    float WorstCorrection = 0.0f;
    float Apart = 0.0f; // between where on the ground each machine has the rider at the end, once it stands still
};

Vec3d PlaceOnGround(const SimWorld& machine, EntityId pawn, EntityId ground)
{
    const Quatf turned = machine.Entities.TryGet<LocalTransform>(ground)->Value.Rotation;
    return turned.Conjugate().RotateVector(machine.PositionOf(pawn) - machine.PositionOf(ground));
}

RideResult Ride(const std::function<Transform3f(double)>& path, bool keepsGround, bool stands)
{
    ConvergenceRig rig(NetImpairment{ .LatencySteps = 4 }, [](PhysicsWorld&) {});
    rig.GroundPath = path;
    rig.KeepsGround = keepsGround;
    EXPECT_TRUE(rig.Join(600));
    for (int step = 0; step < 180; ++step)
        rig.Advance(ScriptTick{});
    EXPECT_TRUE(rig.ClientGround.IsValid());
    RideResult ride;
    for (int step = 0; step < 480; ++step)
    {
        const int beat = step % 120;
        const bool moves = !stands && step < 360;
        const float walk = !moves || beat >= 30 ? 0.0f : (step / 120 % 2 == 0 ? 0.3f : -0.3f);
        rig.Advance({ .Forward = walk, .Jump = moves && beat == 60 });
        ride.WorstCorrection = std::max(ride.WorstCorrection, rig.Prediction.LastResetMeters());
    }
    const Vec3d onHost = PlaceOnGround(rig.Authority, rig.AuthorityPawn, rig.AuthorityGround);
    EXPECT_GT(onHost.Y, 1.0f) << "it fell off on the host";
    ride.Apart = (PlaceOnGround(rig.Mirror, rig.ClientPawn, rig.ClientGround) - onHost).Magnitude();
    EXPECT_EQ(rig.Prediction.Snaps(), 0u);
    return ride;
}
} // namespace

TEST(PredictionConvergence, AClientStandsWhereTheHostHasItOnMovingGround)
{
    for (const auto& path : { &LiftAt, &TurningTramAt })
    {
        SCOPED_TRACE(path == &LiftAt ? "lift" : "turning tram");
        const RideResult ride = Ride(path, true, true);
        EXPECT_LT(ride.WorstCorrection, 0.005f);
        EXPECT_LT(ride.Apart, 0.02f);
        const RideResult without = Ride(path, false, true);
        EXPECT_GT(std::max(without.WorstCorrection, without.Apart), 0.03f) << "without where the ground was it is well off";
    }
}

// A jump takes the ground's speed with it, and the lift a client sees is at another point of its way than the host's.
TEST(PredictionConvergence, AClientThatWalksAndJumpsOnMovingGroundLandsWhereTheHostHasIt)
{
    for (const auto& path : { &LiftAt, &TramAt })
    {
        SCOPED_TRACE(path == &LiftAt ? "lift" : "tram");
        const RideResult ride = Ride(path, true, false);
        EXPECT_LT(ride.WorstCorrection, 0.1f);
        EXPECT_LT(ride.Apart, 0.02f);
        const RideResult without = Ride(path, false, false);
        EXPECT_GT(std::max(without.WorstCorrection, without.Apart), 0.03f) << "without where the ground was it is well off";
    }
}
