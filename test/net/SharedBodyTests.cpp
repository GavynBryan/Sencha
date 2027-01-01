// A level's crates in a session: the host sends them, and a client shows each where the host had it
// (docs/physics/rigid-bodies.md, "Bodies on a client").

#include "../physics/ClientScene.h"

#include <app/SharedMotion.h>
#include <core/config/EngineConfig.h>
#include <net/ClientPrediction.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSnapshotAck.h>
#include <net/NetSpawnPrefab.h>
#include <net/NetTickEstimator.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationInterpolation.h>
#include <net/ReplicationRuntime.h>
#include <net/ReplicationSnapshot.h>
#include <runtime/RuntimeFrameLoop.h>
#include <spline/Spline.h>
#include <spline/SplineFollowSystem.h>
#include <world/scene/SceneInstance.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <deque>
#include <iostream>
#include <map>
#include <span>
#include <vector>

namespace
{
constexpr float kDt = ClientScene::kDt;
constexpr std::uint64_t kRoundTripMicroseconds = 100'000;
constexpr std::uint64_t kFlightTicks = 3;
constexpr std::uint64_t kSnapshotEvery = 2;

struct Tables
{
    Tables()
    {
        ComponentRegistrar components(&Schema, nullptr, &Layout);
        RegisterEngineComponents(components);
        Schema.Seal();
        Layout.Seal();
    }

    WorldComponentSchema Schema;
    ReplicationLayout Layout;
};

// What the engine moves before its physics step, whichever machine it runs on.
class SplineMover
{
public:
    void Move(World& world, PhysicsContext& context, std::uint64_t tick)
    {
        FixedLogicContext logic{ .Config = Config,
                                 .Runtime = Frames,
                                 .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = tick },
                                 .Entities = world,
                                 .Partitions = context.Partitions };
        System.FixedLogic(logic);
    }

private:
    EngineConfig Config;
    RuntimeFrameLoop Frames;
    SplineFollowSystem System;
};

class HostScene : public CarryScene
{
protected:
    void BeforeStep(PhysicsContext& context) override
    {
        Splines.Move(Entities(), context, 0);
        CarryScene::BeforeStep(context);
    }

private:
    SplineMover Splines;
};

// Shows what arrived a little behind the host, as the engine does before its physics step.
class WatchingClient : public ClientScene
{
public:
    explicit WatchingClient(const ReplicationLayout& layout)
    {
        Prediction.Bind(layout);
        Playback.SetSnapshotInterval(kSnapshotEvery);
        Clock.Observe(100, 100, kRoundTripMicroseconds, kDt);
    }

    std::uint64_t Shows(std::uint64_t tick) const { return Playback.PresentedAuthorityTick(Clock, tick); }

    ReplicationInterpolation Playback;
    ClientPrediction Prediction;
    NetTickEstimator Clock;
    std::uint64_t Now = 0;

protected:
    void BeforeStep(PhysicsContext& context) override
    {
        FixedLogicContext logic{ .Config = Config,
                                 .Runtime = Frames,
                                 .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = Now },
                                 .Entities = Entities(),
                                 .Partitions = context.Partitions };
        Splines.Move(Entities(), context, Now);
        ReplicationInterpolationSystem(Playback, Prediction, Clock).FixedLogic(logic);
        ClientScene::BeforeStep(context);
    }

private:
    EngineConfig Config;
    RuntimeFrameLoop Frames;
    SplineMover Splines;
};

// One level on two machines, 100 ms apart there and back.
struct Session
{
    Session()
        : Client(Shared.Layout)
    {
    }

    // The same level, so the same authored ids, on both.
    template <typename Place>
    EntityId InBoth(const Place& place)
    {
        const EntityId here = place(static_cast<CarryScene&>(Host));
        Counterpart[here] = place(static_cast<CarryScene&>(Client));
        return here;
    }

    void Send(std::uint64_t tick)
    {
        Bodies.Share(Host.Entities(), Host.Logging.GetLogger("net"));
        Changes.Update(Host.Entities(), Shared.Layout, HostIdentity, ++Generation);
        SnapshotWriteRequest write;
        write.Changes = &Changes;
        write.Layout = &Shared.Layout;
        write.Peer = &Peer;
        write.Tick = tick;
        write.Sequence = Peer.NextSnapshotSequence();
        std::vector<std::byte> bytes(kNetMaxSnapshotBytes);
        const SnapshotWriteResult written = ReplicationWriteSnapshot(write, bytes);
        ASSERT_TRUE(written.Ok);
        bytes.resize(written.BytesWritten);
        BytesSent += bytes.size();
        InFlight.push_back({ tick + kFlightTicks, std::move(bytes) });
    }

    void Receive(std::uint64_t tick)
    {
        while (!InFlight.empty() && InFlight.front().ArrivesAt <= tick)
        {
            SnapshotApplyRequest apply;
            apply.Target = &Client.Entities();
            apply.Schema = &Shared.Schema;
            apply.Layout = &Shared.Layout;
            apply.Identity = &ClientIdentity;
            apply.Interpolation = &Client.Playback;
            const SnapshotApplyResult applied = ReplicationApplySnapshot(apply, InFlight.front().Bytes);
            ASSERT_TRUE(applied.Ok()) << SnapshotApplyErrorToString(applied.Error);
            Ack.Observe(applied.Sequence);
            Peer.Acknowledge(Ack);
            InFlight.pop_front();
        }
    }

    void Run(int ticks)
    {
        for (int step = 0; step < ticks; ++step)
        {
            ++Now;
            Host.Tick();
            for (const auto& [here, there] : Counterpart)
                Past[here].push_back(Host.Reader().TryGet<LocalTransform>(here)->Value);
            if (Connected && Now % kSnapshotEvery == 0)
                Send(Now);
            Receive(Now);
            Client.Now = Now;
            Client.Tick();
        }
    }

    // How far the client's body is from where the host had it on the tick the client shows.
    float Off(EntityId here)
    {
        const std::uint64_t shown = Client.Shows(Now);
        const Transform3f& was = Past[here][static_cast<std::size_t>(shown - 1)];
        return (Client.PoseOf(Counterpart[here]).Position - was.Position).Magnitude();
    }

    Tables Shared;
    HostScene Host;
    WatchingClient Client;
    SharedMotion Bodies;
    ReplicationAuthorityIdentity HostIdentity;
    ReplicationChangeStore Changes;
    ReplicationPeerState Peer;
    ReplicationClientIdentity ClientIdentity;
    NetSnapshotAck Ack;
    struct Datagram
    {
        std::uint64_t ArrivesAt = 0;
        std::vector<std::byte> Bytes;
    };
    std::deque<Datagram> InFlight;
    std::map<EntityId, EntityId> Counterpart;
    std::map<EntityId, std::vector<Transform3f>> Past; // from tick 1
    std::uint64_t Generation = 0;
    std::uint64_t Now = 0;
    std::size_t BytesSent = 0;
    bool Connected = true;
};

EntityId FallingBox(CarryScene& scene, int index)
{
    const float along = static_cast<float>(index);
    const EntityId box = scene.Box(Vec3d(0.3f * along, 2.0f + 0.7f * along, 0.1f * along), 10.0f, 0.25f);
    scene.Entities().TryGet<RigidBody>(box)->AngularVelocity = Vec3d(2.0f, 0.5f * along, 1.0f);
    return box;
}
} // namespace

TEST(SharedBody, EveryCrateIsWhereTheHostHadItAndRestsWhereItRests)
{
    Session session;
    std::vector<EntityId> crates;
    for (int index = 0; index < 8; ++index)
        crates.push_back(session.InBoth([&](CarryScene& scene) { return FallingBox(scene, index); }));

    session.Run(30);
    float worstSent = 0.0f;
    float worstBetween = 0.0f;
    for (int tick = 0; tick < 300; ++tick)
    {
        session.Run(1);
        float& worst = session.Client.Shows(session.Now) % kSnapshotEvery == 0 ? worstSent : worstBetween;
        for (const EntityId crate : crates)
            worst = std::max(worst, session.Off(crate));
    }
    std::cout << "[ measured ] " << worstSent << " m apart at most on a tick that was sent, " << worstBetween
              << " m between two\n";
    EXPECT_LT(worstSent, 0.0005f) << "as finely as a pose is sent";
    EXPECT_LT(worstBetween, 0.05f) << "a bounce between two poses is drawn as a straight line";

    session.Run(300);
    for (const EntityId crate : crates)
    {
        ASSERT_TRUE(session.Host.Reader().TryGet<RigidBody>(crate)->Asleep);
        EXPECT_LT(session.Off(crate), 0.0005f) << "as finely as a pose is sent";
        EXPECT_EQ(session.Client.VelocityOf(session.Counterpart[crate]), Vec3d::Zero());
    }
}

// It would otherwise cross the room in one tick, and throw off whoever is in the way.
TEST(SharedBody, OneThatMovedBeforeAClientJoinedIsPutWhereItIs)
{
    Session session;
    const EntityId crate =
        session.InBoth([](CarryScene& scene) { return scene.Box(Vec3d(0.0f, 0.26f, 0.0f), 10.0f); });
    session.Connected = false;
    session.Run(5);
    session.Host.Simulation().SetLinearVelocity(session.Host.BodyOf(crate), Vec3d(4.0f, 3.0f, 0.0f));
    session.Run(400);
    ASSERT_GT(session.Host.PoseOf(crate).Position.X, 1.0f);
    ASSERT_TRUE(session.Host.Reader().TryGet<RigidBody>(crate)->Asleep);

    session.Connected = true;
    const EntityId there = session.Counterpart[crate];
    for (int tick = 0; tick < 30; ++tick)
    {
        session.Run(1);
        EXPECT_LT(session.Client.VelocityOf(there).Magnitude(), 0.01f);
    }
    EXPECT_LT(session.Off(crate), 0.0005f);
}

TEST(SharedBody, WhatRestsCostsNothingAndWhatMovesLessThanAKilobyteASecond)
{
    constexpr int kCrates = 20;
    Session session;
    for (int index = 0; index < kCrates; ++index)
        (void)session.InBoth([&](CarryScene& scene) {
            const EntityId box = scene.Box(Vec3d(2.0f * static_cast<float>(index % 5), 1.0f, 2.0f * static_cast<float>(index / 5)), 10.0f);
            RigidBody& body = *scene.Entities().TryGet<RigidBody>(box);
            body.GravityScale = 0.0f;
            body.AngularVelocity = Vec3d(1.0f, 2.0f, 3.0f);
            body.LinearVelocity = Vec3d(0.0f, 0.3f, 0.0f);
            return box;
        });
    session.Run(30);
    const std::size_t before = session.BytesSent;
    session.Run(60);
    const float each = static_cast<float>(session.BytesSent - before) / static_cast<float>(kCrates);
    std::cout << "[ measured ] " << each << " bytes a second for each crate that moves\n";
    EXPECT_LT(each, 1000.0f);

    for (const auto& [here, there] : session.Counterpart)
        session.Host.Simulation().SetBodyGravity(session.Host.BodyOf(here), 1.0f, Vec3d::Up());
    for (const auto& [here, there] : session.Counterpart)
        session.Host.Entities().TryGet<RigidBody>(here)->GravityScale = 1.0f;
    session.Run(600);
    const std::size_t atRest = session.BytesSent;
    session.Run(60);
    EXPECT_LT(session.BytesSent - atRest, 30u * 40u) << "the empty snapshots alone";
}

TEST(SharedBody, AClientIsToldWhatAPlayerCarriesAndSeesItGo)
{
    Session session;
    const EntityId player = session.InBoth([](CarryScene& scene) { return scene.Character(Vec3d::Zero()); });
    const EntityId crate =
        session.InBoth([](CarryScene& scene) { return scene.Box(Vec3d(0.0f, 0.26f, -1.6f), 10.0f); });
    MarkReplicated(session.Host.Entities(), player);
    session.Run(20);
    ASSERT_TRUE(session.Host.Take(player, crate).Accepted());
    session.Run(90);
    EXPECT_EQ(session.Client.Verbs.Body(session.Counterpart[player]), session.Counterpart[crate]);
    EXPECT_LT(session.Off(crate), 0.01f);
    EXPECT_GT(session.Client.PoseOf(session.Counterpart[crate]).Position.Y, 0.8f) << "held up";

    ASSERT_TRUE(session.Host.Drop(player, 5.0f).Accepted());
    session.Run(20);
    EXPECT_FALSE(session.Client.Verbs.Carrying(session.Counterpart[player]));
    EXPECT_LT(session.Off(crate), 0.01f);
}

// The crate has no gravity of its own until it is taken up, a second into the session.
TEST(SharedBody, AClientIsToldTheGravityThatWhatAPlayerTakesUpIsGiven)
{
    const Transform3f wall(Vec3d(0.0f, 40.0f, 0.0f), CanonicalGravityFrame(TurnedByDegrees(0.0f, 0.0f, 90.0f)).value(),
                           Vec3d::One());
    Session session;
    (void)session.InBoth([&](CarryScene& scene) {
        return scene.Solid(wall * scene.At(Vec3d(0.0f, -0.5f, 0.0f)), Vec3d(10.0f, 0.5f, 10.0f), std::nullopt);
    });
    const EntityId player = session.InBoth([&](CarryScene& scene) { return scene.CharacterStanding(wall); });
    const EntityId crate = session.InBoth([&](CarryScene& scene) {
        const EntityId box = scene.Solid(wall * scene.At(Vec3d(0.0f, 0.25f, -1.6f)), Vec3d(0.25f, 0.25f, 0.25f),
                                         BodyMotion::Dynamic);
        scene.Entities().TryGet<RigidBody>(box)->Asleep = true;
        return box;
    });
    MarkReplicated(session.Host.Entities(), player);
    session.Run(20);
    const World& client = session.Client.Reader();
    const EntityId there = session.Counterpart[crate];
    ASSERT_FALSE(client.HasComponent<GravityFrame>(there));

    ASSERT_TRUE(session.Host.Take(player, crate).Accepted());
    session.Run(90);
    EXPECT_TRUE(SameFrameBytes(GravityFrameOf(client, there), GravityFrameOf(session.Host.Reader(), crate)));
    EXPECT_EQ(UpOf(client, there), wall.Rotation.RotateVector(Vec3d::Up()));
    ASSERT_TRUE(session.Host.Drop(player).Accepted());
    session.Run(90);
    EXPECT_LT(session.Off(crate), 0.01f);
    EXPECT_EQ(UpOf(client, there), wall.Rotation.RotateVector(Vec3d::Up()));
}

TEST(SharedBody, TheHostSharesWhatAClientCanKnow)
{
    CarryScene scene;
    World& world = scene.Entities();
    SharedMotion bodies;
    Logger& log = scene.Logging.GetLogger("net");
    const auto isShared = [&](EntityId entity) { return world.HasComponent<NetReplicated>(entity); };
    const EntityId authored = scene.Crate(Vec3d(0.0f, 1.0f, 0.0f));
    const EntityId platform = scene.Solid(scene.At(Vec3d(4.0f, 1.0f, 0.0f)), Vec3d::One(), BodyMotion::Kinematic);
    const EntityId follower = scene.Solid(scene.At(Vec3d(16.0f, 1.0f, 0.0f)), Vec3d::One(), BodyMotion::Kinematic);
    world.AddComponent<SplineFollower>(follower, {});
    const EntityId debris = scene.Crate(Vec3d(12.0f, 1.0f, 0.0f));
    world.TryGet<RigidBody>(debris)->SimulatedBy = BodySimulator::EachMachine;
    const auto madeHere = [&] {
        const EntityId crate = scene.Crate(Vec3d(8.0f, 1.0f, 0.0f));
        world.RemoveComponent<PersistentIdComponent>(crate);
        return crate;
    };
    const AssetId prefab{ 0xC4A7E };
    const EntityId root = madeHere();
    const EntityId part = madeHere();
    const SceneInstanceId group = MintRuntimeSceneInstanceId();
    world.AddComponent<SceneInstance>(root, { .Source = prefab, .Id = group });
    world.AddComponent<SceneInstance>(part, { .Source = prefab, .Id = group });
    world.AddComponent<Parent>(part, { root });
    const EntityId fromCode = madeHere();

    bodies.Share(world, log);
    bodies.Share(world, log);
    EXPECT_TRUE(isShared(authored));
    EXPECT_FALSE(isShared(platform)) << "what moves it is not physics";
    EXPECT_FALSE(isShared(debris));
    EXPECT_TRUE(isShared(root));
    EXPECT_TRUE(isShared(follower));
    EXPECT_EQ(world.TryGet<NetSpawnPrefab>(root)->Scene, prefab) << "a client makes the same one";
    EXPECT_FALSE(isShared(part));
    EXPECT_FALSE(isShared(fromCode));
    EXPECT_EQ(scene.Lines.Warnings().size(), 2u) << "each once";
}

// A client has the follower and its spline too, and does not move it: it shows the host's.
TEST(SharedBody, APlatformOnASplineIsWhereTheHostHadItAndGoesAtItsSpeed)
{
    Session session;
    const EntityId platform = session.InBoth([](CarryScene& scene) {
        const EntityId track = scene.Entities().CreateEntity();
        scene.Entities().AddComponent(track, LocalTransform{ Transform3f::Translation(Vec3d(0, 1, 0)) });
        const SplineKnot knots[] = { {}, { .Position = Vec3d(0, 4, -8) } };
        SetSpline(scene.Entities(), track, knots, false);
        const EntityId made = scene.Solid(scene.At(Vec3d(9, 1, 0)), Vec3d(1.5f, 0.2f, 1.5f), BodyMotion::Kinematic);
        scene.Entities().AddComponent(
            made, SplineFollower{ .Spline = { .Entity = track, .Target = {} }, .Speed = 2.0f, .Acceleration = 2.0f });
        return made;
    });
    session.Run(30);
    float worst = 0.0f;
    float fastest = 0.0f;
    for (int tick = 0; tick < 900; ++tick)
    {
        session.Run(1);
        worst = std::max(worst, session.Off(platform));
        fastest = std::max(fastest, session.Client.VelocityOf(session.Counterpart[platform]).Magnitude());
    }
    EXPECT_LT(worst, 0.001f);
    EXPECT_NEAR(fastest, 2.0f, 0.05f);
    EXPECT_EQ(session.Client.Reader().TryGet<SplineFollower>(session.Counterpart[platform])->CurrentSpeed, 0.0f)
        << "the client moved it itself";
}
