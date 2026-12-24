// A character crosses a tilted link on the authority, and a client that is sent it draws it turning
// upright, and so the view under it: docs/gameplay/relocation.md, "Righting a mirrored body".

#include "../support/TiltedLinkTraveller.h"

#include <core/config/EngineConfig.h>
#include <net/ClientPrediction.h>
#include <net/NetReplicationComponents.h>
#include <net/NetTickEstimator.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationCodec.h>
#include <net/ReplicationInterpolation.h>
#include <net/ReplicationLayout.h>
#include <net/ReplicationSchemas.h>
#include <net/ReplicationSnapshot.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/GravityFrame.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformPropagation.h>

#include "../support/TurnedUps.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using namespace tilted_link_traveller;

namespace
{
    constexpr float kRightingSeconds = 0.3f;
    constexpr AimAngles kAim{ 0.4f, -0.3f };
    constexpr double kFrames[] = { 0.125, 0.375, 0.625, 0.875 };
    // What a rotation sent in 12 bits a component is out by, twice: the body's and its lean's.
    constexpr float kWireRadians = 3.0e-3f;
    constexpr std::size_t kSnapshotBytes = 16 * 1024;

    ReplicationLayout EngineLayout()
    {
        ReplicationLayout layout;
        ComponentRegistrar registrar(nullptr, nullptr, &layout);
        RegisterEngineComponents(registrar);
        layout.Seal();
        return layout;
    }

    template <typename T>
    bool SameBits(const T& a, const T& b)
    {
        return std::memcmp(&a, &b, sizeof(T)) == 0;
    }

    // The authority: the traveller, and the snapshots of it one peer is sent.
    struct Host : Traveller
    {
        explicit Host(const Passage& passage, float startInFront = 1.0f, const Quatf& stands = Quatf::Identity())
            : Traveller(passage, kAim, startInFront, stands)
        {
            Entities().AddComponent(Pawn, NetReplicated{});
        }

        std::vector<std::byte> Snapshot()
        {
            Changes.Update(Entities(), Layout, Identity, ++Generation);
            std::vector<std::byte> bytes(kSnapshotBytes);
            SnapshotWriteRequest write;
            write.Changes = &Changes;
            write.Layout = &Layout;
            write.Peer = &Peer;
            write.Tick = Ticks;
            write.Sequence = Peer.NextSnapshotSequence();
            const SnapshotWriteResult written = ReplicationWriteSnapshot(write, bytes);
            EXPECT_TRUE(written.Ok);
            bytes.resize(written.BytesWritten);
            return bytes;
        }

        void TurnBy(float yaw) { Entities().TryGet<LookOrientation>(Pawn)->Yaw += yaw; }
        [[nodiscard]] Quatf PawnRotation()
        {
            return std::as_const(Entities()).TryGet<LocalTransform>(Pawn)->Value.Rotation;
        }

        // A peer that is told of everything afresh, as one that joins is.
        void ForgetPeer()
        {
            Peer = {};
            Received = {};
        }

        ReplicationLayout Layout = EngineLayout();
        ReplicationAuthorityIdentity Identity;
        ReplicationChangeStore Changes;
        ReplicationPeerState Peer;
        NetSnapshotAck Received;
        std::uint64_t Generation = 0;
    };

    // The client: the same level, the body it is sent, and what hangs from that on this machine.
    struct Mirror : Traveller
    {
        explicit Mirror(const Passage& passage)
            : Traveller(passage, kAim, 0.31f)
        {
            World& world = Entities();
            world.DestroyEntity(Camera);
            world.DestroyEntity(Pawn);
            Pawn = {};
            world.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
            Interpolation.SetDelayTicks(1);
            AuthorityClock.Observe(100, 100, 0, kDt);
        }

        void Receive(Host& host, std::span<const std::byte> bytes)
        {
            SnapshotApplyRequest apply;
            apply.Target = &Entities();
            apply.Schema = &Zones.Schema;
            apply.Layout = &host.Layout;
            apply.Identity = &Identity;
            apply.Interpolation = &Interpolation;
            const SnapshotApplyResult applied = ReplicationApplySnapshot(apply, bytes);
            ASSERT_TRUE(applied.Complete()) << SnapshotApplyErrorToString(applied.Error);
            host.Received.Observe(applied.Sequence);
            host.Peer.Acknowledge(host.Received);
            if (const EntityId body = Identity.TryResolve(host.Identity.TryFind(host.Pawn)); body != Pawn)
                Follow(body);
        }

        void Follow(EntityId body)
        {
            Pawn = body;
            World& world = Entities();
            Camera = HangOn(world, Pawn, At(Vec3d(0.0f, kEyeHeight, 0.0f)));
            world.AddComponent(Camera, CameraComponent{});
            Hand = HangOn(world, Pawn, kHand);
            Pack = HangOn(world, Pawn, kPack);
            world.AddComponent(Pack, WorldTransformHistory{});
        }

        void Leave()
        {
            for (const EntityId part : { Camera, Hand, Pack })
                Entities().DestroyEntity(part);
            ASSERT_FALSE(Identity.All().empty());
            EXPECT_TRUE(ReplicationReleaseClientEntity(Identity, Identity.All().begin()->first, Entities(), nullptr,
                                                       &Interpolation, true));
            Pawn = {};
        }

        // The client's tick, at the authority's `tick`.
        void TickAt(std::uint64_t tick)
        {
            World& world = Entities();
            FixedLogicContext context{ .Config = Config,
                                       .Runtime = Frames,
                                       .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = tick },
                                       .Entities = world,
                                       .Partitions = Partitions };
            Presenting.FixedLogic(context);
            PropagateTransforms(world, Partitions, TransformPropagationDomain::Simulation);
            CaptureWorldTransformHistory(world, Partitions, false);
            SetFrameRelocationsTicksRun(world, ++Ticks);
            world.AdvanceFrame();
        }

        void DrawFrame(double alpha)
        {
            RightBody(alpha);
            Righting().Update(Entities(), Camera, Clock(alpha));
            ClearFrameRelocations(Entities());
        }

        [[nodiscard]] Transform3f Drawn(EntityId entity, double alpha)
        {
            return PresentationPoseOf(Entities(), entity, alpha);
        }
        [[nodiscard]] Transform3f Placed(double alpha) { return PlacedPoseOf(Entities(), Pawn, alpha); }
        // The eye from the body's centre, and which way it looks.
        [[nodiscard]] Transform3f ViewOffBody(double alpha)
        {
            Transform3f view = LeanedPose(PlacedPoseOf(Entities(), Camera, alpha), Lean());
            view.Position = view.Position - Placed(alpha).Position;
            return view;
        }
        [[nodiscard]] float TurnedOff(double alpha)
        {
            return AngleBetween(Drawn(Pawn, alpha).Rotation, Placed(alpha).Rotation);
        }
        // A part of the body from the body's centre, both as drawn.
        [[nodiscard]] Vec3d DrawnOffBody(EntityId part, double alpha)
        {
            return Drawn(part, alpha).Position - Drawn(Pawn, alpha).Position;
        }
        [[nodiscard]] bool StandsUpright(double alpha) { return SameBits(Drawn(Pawn, alpha), Placed(alpha)); }
        [[nodiscard]] std::size_t Following()
        {
            const PresentationLeans* leans = std::as_const(Entities()).TryGetResource<PresentationLeans>();
            return leans != nullptr ? leans->FollowerCount() : 0;
        }

        inline static const Transform3f kHand = At(Vec3d(0.4f, 0.2f, -0.3f), 20.0f);
        inline static const Transform3f kPack = At(Vec3d(0.0f, 0.4f, 0.3f), 35.0f);

        ReplicationClientIdentity Identity;
        ReplicationInterpolation Interpolation;
        ClientPrediction Prediction;
        NetTickEstimator AuthorityClock;
        ReplicationInterpolationSystem Presenting{ Interpolation, Prediction, AuthorityClock };
        EngineConfig Config;
        RuntimeFrameLoop Frames;
        EntityId Hand;
        EntityId Pack;
    };

    struct Machines
    {
        explicit Machines(const Passage& passage, float startInFront = 1.0f, const Quatf& stands = Quatf::Identity())
            : Authority(passage, startInFront, stands)
            , Client(passage)
        {
            Client.Interpolation.SetSnapshotInterval(1);
        }

        // A tick on each machine, with the authority's snapshot between them unless it is lost.
        template <typename HostTick>
        void Tick(HostTick&& tick, bool delivered = true)
        {
            tick();
            const std::vector<std::byte> sent = Authority.Snapshot();
            Bytes.push_back(sent);
            if (delivered)
                Client.Receive(Authority, sent);
            if (Client.Pawn.IsValid())
                Client.TickAt(Authority.Ticks);
        }
        void Tick(bool delivered = true)
        {
            Tick([&] { Authority.Tick(); }, delivered);
        }

        // Stops before the first frame the client draws the body in under `serial`; every tick before has had one.
        void TickUntilDrawn(std::uint32_t serial)
        {
            for (int tick = 0; tick < 80 && !DrawsUnder(serial); ++tick)
            {
                if (Client.Pawn.IsValid())
                    Client.DrawFrame(kFrames[3]);
                Tick();
            }
            ASSERT_TRUE(DrawsUnder(serial));
        }
        [[nodiscard]] bool DrawsUnder(std::uint32_t serial)
        {
            return Client.Pawn.IsValid() && Client.Serial() == serial;
        }

        Host Authority;
        Mirror Client;
        std::vector<std::vector<std::byte>> Bytes;
    };

    // Drawn from here on, the body and the view of it turn upright once and end `kRightingSeconds` after `crossedAt`.
    void ExpectTurnsUprightOnce(Machines& link, double crossedAt)
    {
        Mirror& client = link.Client;
        float bodyLeft = 4.0f;
        float viewLeft = 4.0f;
        bool ended = false;
        for (int tick = 0; tick < 24; ++tick, link.Tick())
            for (const double alpha : kFrames)
            {
                client.DrawFrame(alpha);
                const double since = client.Clock(alpha).Seconds() - crossedAt;
                const float body = client.TurnedOff(alpha);
                const float view = AngleBetween(client.Lean().Turn, Quatf::Identity());
                EXPECT_LE(body, bodyLeft + 1.0e-3f) << since;
                EXPECT_LE(view, viewLeft + 1.0e-3f) << since;
                bodyLeft = body;
                viewLeft = view;
                ended = since >= kRightingSeconds;
                EXPECT_EQ(client.StandsUpright(alpha), ended) << since;
                EXPECT_EQ(SameBits(client.Drawn(client.Pack, alpha), PlacedPoseOf(client.Entities(), client.Pack, alpha)),
                          ended)
                    << since;
                EXPECT_EQ(client.Lean().IsSettled(), ended) << since;
            }
        EXPECT_TRUE(ended);
        EXPECT_EQ(client.Following(), 0u);
    }

    Transform3f ASecondLink() { return Aperture(Vec3d(7.0f, 3.0f, -2.0f), 70.0f, 25.0f, 15.0f); }
}

// Whatever is lost on the way, a mirror's gravity turns on the tick its body is first drawn past the link.
TEST(MirroredGravityFrame, ItIsDrawnWithTheSerialAndThePoseItCameWithWhateverIsLost)
{
    const Quatf onAWall = *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(90.0f, 0.0f, 0.0f)));
    const auto frameOf = [](Traveller& traveller) {
        return std::as_const(traveller.Entities()).TryGet<GravityFrame>(traveller.Pawn)->Rotation;
    };
    // One in so many datagrams arrives, counted from the crossing.
    for (const int everyOther : { 1, 2, 5, 9 })
    {
        SCOPED_TRACE(everyOther);
        Machines link(Tilted().front());
        link.TickUntilDrawn(0);
        int sinceCrossing = -1;
        int held = 0;
        int turned = 0;
        for (int tick = 0; tick < 80; ++tick)
        {
            link.Tick(
                [&] {
                    link.Authority.Tick();
                    if (link.Authority.Serial() == 1)
                    {
                        ++sinceCrossing;
                        EXPECT_TRUE(SetGravityFrame(link.Authority.Entities(), link.Authority.Pawn, onAWall, { "test" }));
                    }
                },
                sinceCrossing < 0 ? everyOther < 9 || tick % 2 == 0 : sinceCrossing % everyOther == everyOther - 1);
            const bool pastTheLink = link.Client.Serial() == 1;
            EXPECT_EQ(frameOf(link.Client), pastTheLink ? onAWall : Quatf::Identity()) << "tick " << tick;
            held += !pastTheLink && sinceCrossing >= 0 ? 1 : 0;
            turned += pastTheLink ? 1 : 0;
        }
        EXPECT_GT(held, 0) << "the mirror never lagged the authority";
        EXPECT_GT(turned, 0);
    }
}

// Through a link that carries gravity, sampled at every time a frame may be drawn and whatever is lost: on whichever
// side the body is drawn it stands and falls as it does on that side, and it leans from nothing.
TEST(MirroredGravityFrame, ABodyCarriedWithItsGravityIsNeverSeenTurnedEarlyOrLate)
{
    std::vector<Passage> passages = Tilted();
    passages.push_back(WallToWall());
    for (Passage& passage : passages)
    {
        passage.Gravity = LinkGravity::Carried;
        for (const int everyOther : { 1, 3, 7 })
        {
            SCOPED_TRACE(::testing::Message() << passage << ", one in " << everyOther << " arrives");
            Machines link(passage);
            Mirror& client = link.Client;
            link.TickUntilDrawn(0);
            int seenPast = 0;
            for (int tick = 0; tick < 60; ++tick)
            {
                link.Tick(tick % everyOther == 0);
                const bool isPast = client.Serial() == 1;
                seenPast += isPast ? 1 : 0;
                const GravityFrame expected = isPast ? CarriedGravityFrame({}, client.Door().AToB.Rotation) : GravityFrame{};
                ASSERT_TRUE(SameFrameBytes(client.Frame(), expected)) << "tick " << tick;
                for (const double alpha : kFrames)
                {
                    client.DrawFrame(alpha);
                    ASSERT_EQ(client.Drawn(client.Pawn, alpha).Position.X > 20.0f, isPast) << "tick " << tick;
                    ASSERT_LT(AngleBetween(client.Drawn(client.Pawn, alpha).Rotation, StandingRotation(expected, kAim.Yaw)),
                              kWireRadians)
                        << "tick " << tick;
                    ASSERT_TRUE(client.StandsUpright(alpha));
                    ASSERT_TRUE(client.Lean().IsSettled());
                }
                ASSERT_EQ(client.Following(), 0u);
            }
            EXPECT_GT(seenPast, 5);
        }
    }
}

TEST(MirroredRighting, TheFirstPoseAMirrorIsDrawnPastATiltedLinkIsTheOneTheLinkCarried)
{
    for (const Passage& passage : Tilted())
    {
        SCOPED_TRACE(passage);
        Machines link(passage);
        link.TickUntilDrawn(0);
        for (int tick = 0; tick < 3; ++tick)
            link.Tick();
        Mirror& client = link.Client;
        Quatf bodyBefore;
        Transform3f viewBefore;
        while (client.Serial() == 0)
        {
            client.DrawFrame(1.0);
            bodyBefore = client.Drawn(client.Pawn, 1.0).Rotation;
            viewBefore = client.ViewOffBody(1.0);
            EXPECT_TRUE(client.StandsUpright(1.0));
            link.Tick();
        }
        client.DrawFrame(0.0);

        const Quatf through = link.Authority.Door().AToB.Rotation;
        const Transform3f body = client.Drawn(client.Pawn, 0.0);
        EXPECT_LT(AngleBetween(body.Rotation, through * bodyBefore), kWireRadians);
        EXPECT_TRUE(KeepsWorldUp(client.Placed(0.0).Rotation));
        EXPECT_EQ(body.Position, client.Placed(0.0).Position);
        // The parts and the view are carried with it.
        ExpectSameView(client.Drawn(client.Hand, 0.0), body * Mirror::kHand, 1.0e-4f, 1.0e-3f);
        ExpectSameView(client.Drawn(client.Pack, 0.0), body * Mirror::kPack, 1.0e-3f, 1.0e-3f);
        ExpectSameView(client.ViewOffBody(0.0),
                       { through.RotateVector(viewBefore.Position), through * viewBefore.Rotation, Vec3d::One() },
                       kWireRadians, kWireRadians);
    }
}

TEST(MirroredRighting, ItTurnsUprightWithoutTurningBackAndEndsOnTheUprightPoseExactly)
{
    for (const Passage& passage : Tilted())
    {
        SCOPED_TRACE(passage);
        Machines link(passage);
        link.TickUntilDrawn(1);
        ExpectTurnsUprightOnce(link, link.Client.Clock(0.0).Seconds());
    }
}

TEST(MirroredRighting, TheLeanStartsWhenTheCrossingIsDrawnAndNotWhenItArrives)
{
    Machines link(FloorToWall());
    link.Client.Interpolation.SetDelayTicks(6);
    int arrivedAhead = 0;
    link.TickUntilDrawn(0);
    while (link.Client.Serial() == 0)
    {
        link.Client.DrawFrame(0.5);
        EXPECT_EQ(link.Client.Following(), 0u);
        EXPECT_TRUE(link.Client.Lean().IsSettled());
        const PoseCompanions* arrived = link.Client.Interpolation.TryAuthoritativeCompanions(link.Client.Pawn);
        arrivedAhead += arrived != nullptr && arrived->Serial.Value == 1 ? 1 : 0;
        link.Tick();
        ASSERT_LT(link.Client.Ticks, 60u);
    }
    EXPECT_GE(arrivedAhead, 5);
    link.Client.DrawFrame(0.0);
    EXPECT_GT(link.Client.TurnedOff(0.0), 1.0f) << "all of it is left";
}

TEST(MirroredRighting, ACrossingWhoseSnapshotIsLostIsLeantFromOnceTheNextOneArrives)
{
    Machines link(FloorToWall());
    link.TickUntilDrawn(0);
    while (link.Authority.Serial() == 0)
    {
        link.Client.DrawFrame(0.5);
        // The one that would carry it, as every one that might.
        link.Tick(false);
    }
    EXPECT_EQ(link.Client.Serial(), 0u);
    link.TickUntilDrawn(1);
    link.Client.DrawFrame(0.0);
    EXPECT_GT(link.Client.TurnedOff(0.0), 1.0f);
    EXPECT_FALSE(link.Client.Lean().IsSettled());
}

TEST(MirroredRighting, WhatIsNotOneTiltedCrossingFurtherStandsAtOnce)
{
    struct Move
    {
        const char* Name;
        // Whether the snapshot between the two is lost.
        bool Lost;
        void (*Then)(Host&);
    };
    const auto teleport = [](Host& host) {
        ASSERT_EQ(PlaceEntity(host.Entities(), host.Pawn, Vec3d(1.0f, 2.0f, 3.0f)), PlacementOutcome::Placed);
        host.Tick();
    };
    const auto crossAgain = [](Host& host) { host.TickThrough(ASecondLink(), 0.5f); };
    const auto throughAnUprightLink = [](Host& host) { host.TickThrough(At(Vec3d(5.0f, 0.0f, 0.0f), 40.0f), 0.5f); };
    for (const Move& move : { Move{ "two crossings between snapshots", true, crossAgain },
                              Move{ "a teleport in the snapshot of the crossing", true, teleport },
                              Move{ "a teleport in the next snapshot", false, teleport },
                              Move{ "an upright link, which is told as a teleport is", false, throughAnUprightLink } })
    {
        SCOPED_TRACE(move.Name);
        Machines link(FloorToWall(), 5.0f);
        link.TickUntilDrawn(0);
        for (int tick = 0; tick < 4; ++tick)
            link.Tick();
        const Transform3f door = link.Authority.Door().AToB;
        link.Tick([&] { link.Authority.TickThrough(door, 0.5f); }, !move.Lost);
        link.Tick([&] { move.Then(link.Authority); });
        bool leaned = false;
        for (int tick = 0; tick < 8 && link.Client.Serial() != 2; ++tick)
        {
            link.Client.DrawFrame(0.5);
            leaned |= link.Client.Serial() == 1 && link.Client.TurnedOff(0.5) > 1.0f;
            link.Tick();
        }
        ASSERT_EQ(link.Client.Serial(), 2u);
        EXPECT_EQ(leaned, !move.Lost) << "it leaned from the first while that was the one drawn";
        for (const double alpha : kFrames)
        {
            link.Client.DrawFrame(alpha);
            EXPECT_TRUE(link.Client.StandsUpright(alpha));
            EXPECT_TRUE(link.Client.Lean().IsSettled());
            EXPECT_EQ(link.Client.Following(), 0u);
        }
    }
}

TEST(MirroredRighting, ASecondTiltedCrossingGoesOnFromWhatIsDrawn)
{
    Machines link(FloorToWall(), 5.0f);
    link.TickUntilDrawn(0);
    for (int tick = 0; tick < 4; ++tick)
        link.Tick();
    Mirror& client = link.Client;
    link.Tick([&] { link.Authority.TickThrough(link.Authority.Door().AToB, 0.5f); });
    for (int tick = 0; tick < 5; ++tick)
        link.Tick();
    link.Tick([&] { link.Authority.TickThrough(ASecondLink(), 0.5f); });
    Quatf body;
    Vec3d pack;
    Transform3f view;
    while (client.Serial() != 2)
    {
        client.DrawFrame(1.0);
        body = client.Drawn(client.Pawn, 1.0).Rotation;
        pack = client.DrawnOffBody(client.Pack, 1.0);
        view = client.ViewOffBody(1.0);
        link.Tick();
    }
    client.DrawFrame(0.0);
    const Quatf through = ASecondLink().Rotation;
    EXPECT_LT(AngleBetween(client.Drawn(client.Pawn, 0.0).Rotation, through * body), 2.0f * kWireRadians);
    ExpectSameView(client.ViewOffBody(0.0),
                   { through.RotateVector(view.Position), through * view.Rotation, Vec3d::One() }, 5.0e-3f,
                   2.0f * kWireRadians);
    EXPECT_LT((client.DrawnOffBody(client.Pack, 0.0) - through.RotateVector(pack)).Magnitude(), 5.0e-3f);
    EXPECT_EQ(client.Following(), 2u);
    EXPECT_EQ(RelocationSerialOf(client.Entities(), client.Pack), 0u) << "the pack is told of neither";
}

TEST(MirroredRighting, TwoCrossingsDrawnPastInOneFrameLeaveWhatFramesOfTheirOwnWould)
{
    Machines everyTick(FloorToWall(), 5.0f);
    Machines oneFrame(FloorToWall(), 5.0f);
    for (Machines* link : { &everyTick, &oneFrame })
    {
        link->TickUntilDrawn(0);
        for (int tick = 0; tick < 4; ++tick)
            link->Tick();
        link->Client.DrawFrame(1.0);
        link->Tick([&] { link->Authority.TickThrough(link->Authority.Door().AToB, 0.5f); });
        link->Tick([&] { link->Authority.TickThrough(ASecondLink(), 0.5f); });
        while (link->Client.Serial() != 2)
        {
            if (link == &everyTick || link->Client.Serial() == 0)
                link->Client.DrawFrame(1.0);
            link->Tick();
        }
        link->Client.DrawFrame(0.0);
        EXPECT_EQ(link->Client.Following(), 2u);
        EXPECT_GT(link->Client.TurnedOff(0.0), 0.5f);
    }
    Mirror& expected = everyTick.Client;
    Mirror& client = oneFrame.Client;
    ExpectSameView(client.Drawn(client.Pawn, 0.0), expected.Drawn(expected.Pawn, 0.0), 1.0e-4f, 1.0e-3f);
    ExpectSameView(client.Drawn(client.Pack, 0.0), expected.Drawn(expected.Pack, 0.0), 1.0e-4f, 1.0e-3f);
    ExpectSameView(client.ViewOffBody(0.0), expected.ViewOffBody(0.0), 1.0e-4f, 1.0e-3f);
}

TEST(MirroredRighting, OneThatTurnedBeforeItsCrossingArrivedLiesAcrossTheWayItTurnedTo)
{
    Machines link(FloorToWall(), 5.0f);
    link.TickUntilDrawn(0);
    for (int tick = 0; tick < 4; ++tick)
        link.Tick();
    Mirror& client = link.Client;
    client.DrawFrame(1.0);
    const Quatf before = client.Drawn(client.Pawn, 1.0).Rotation;
    const Transform3f door = link.Authority.Door().AToB;
    link.Tick([&] { link.Authority.TickThrough(door, 0.5f); }, false);
    const Quatf stoodUp = link.Authority.PawnRotation();
    link.Tick([&] {
        link.Authority.TurnBy(0.8f);
        link.Authority.Tick();
    });
    link.TickUntilDrawn(1);
    client.DrawFrame(0.0);

    const Quatf turnedSince = link.Authority.PawnRotation() * stoodUp.Conjugate();
    const Transform3f body = client.Drawn(client.Pawn, 0.0);
    EXPECT_LT(AngleBetween(body.Rotation, turnedSince * door.Rotation * before), kWireRadians);
    EXPECT_GT(AngleBetween(body.Rotation, door.Rotation * before), 0.5f);
    ExpectSameView(client.Drawn(client.Pack, 0.0), body * Mirror::kPack, 1.0e-3f, 1.0e-3f);
    ExpectSameView(client.ViewOffBody(0.0),
                   { body.Rotation.RotateVector(Vec3d(0.0f, kEyeHeight, 0.0f)), body.Rotation, Vec3d::One() },
                   kWireRadians, kWireRadians);
    ExpectTurnsUprightOnce(link, client.Clock(0.0).Seconds());
}

TEST(MirroredRighting, OneHungFromSomethingOnThisMachineLeansWithItsParts)
{
    Machines link(FloorToWall(), 5.0f);
    link.TickUntilDrawn(0);
    Mirror& client = link.Client;
    World& world = client.Entities();
    const Transform3f deck{ Vec3d(3.0f, 0.0f, -1.0f), Quatf::FromAxisAngle(Vec3d::Up(), 1.3f), Vec3d::One() };
    const EntityId ship = world.CreateEntity();
    world.AddComponent(ship, LocalTransform{ deck });
    world.AddComponent(ship, WorldTransform{ deck });
    world.AddComponent(client.Pawn, Parent{ ship });
    for (int tick = 0; tick < 4; ++tick)
        link.Tick();
    client.DrawFrame(1.0);
    const Transform3f door = link.Authority.Door().AToB;
    link.Tick([&] { link.Authority.TickThrough(door, 0.5f); });
    link.TickUntilDrawn(1);
    client.DrawFrame(0.0);
    const Transform3f body = client.Drawn(client.Pawn, 0.0);
    EXPECT_GT(client.TurnedOff(0.0), 1.0f);
    ExpectSameView(client.Drawn(client.Pack, 0.0), body * Mirror::kPack, 1.0e-3f, 1.0e-3f);

    for (int tick = 0; tick < 5; ++tick)
        link.Tick();
    link.Tick([&] { link.Authority.TickThrough(ASecondLink(), 0.5f); });
    link.TickUntilDrawn(2);
    client.DrawFrame(0.0);
    EXPECT_EQ(client.Following(), 2u) << "and both go on through the next";
}

TEST(MirroredRighting, ABodyAndItsPartsLeanTogetherOrNotAtAll)
{
    for (const std::size_t roomLeft : { 2u, 1u })
    {
        SCOPED_TRACE(roomLeft);
        Machines link(FloorToWall(), 5.0f);
        link.TickUntilDrawn(0);
        Mirror& client = link.Client;
        const std::vector<EntityId> others =
            AddDrawnBodies(client.Entities(), PresentationLeans::kMostBodies - roomLeft);
        link.Tick();
        const Transform3f door = link.Authority.Door().AToB;
        for (const EntityId body : others)
            RelocateStandingUp(client.Entities(), body, door);
        link.Tick([&] { link.Authority.TickThrough(door, 0.5f); });
        link.TickUntilDrawn(1);
        client.DrawFrame(0.5);

        const bool bothFit = roomLeft == 2;
        EXPECT_EQ(HasLean(client.Entities(), client.Pawn), bothFit);
        EXPECT_EQ(HasLean(client.Entities(), client.Pack), bothFit);
        EXPECT_EQ(client.Following(), bothFit ? PresentationLeans::kMostBodies : others.size());
    }
}

TEST(MirroredRighting, OneTakenOverToPredictMidLeanGoesOnTurningUpright)
{
    Machines link(FloorToWall());
    link.TickUntilDrawn(1);
    Mirror& client = link.Client;
    const double crossedAt = client.Clock(0.0).Seconds();
    for (int tick = 0; tick < 4; ++tick)
    {
        client.DrawFrame(0.5);
        link.Tick();
    }
    client.Prediction.SetPredicted(client.Pawn);
    ExpectTurnsUprightOnce(link, crossedAt);
    EXPECT_EQ(client.Interpolation.TrackedCount(), 0u) << "and it was handed over";
}

TEST(MirroredRighting, OneNoLongerPredictedMidLeanGoesOnTurningUpright)
{
    Machines link(FloorToWall(), 5.0f);
    link.TickUntilDrawn(0);
    Mirror& client = link.Client;
    client.Prediction.SetPredicted(client.Pawn);
    link.Tick();
    client.DrawFrame(0.5);

    const double crossedAt = client.Clock(1.5).Seconds();
    const Transform3f door = link.Authority.Door().AToB;
    client.RelocateThrough(door, 0.5f);
    link.Tick([&] { link.Authority.TickThrough(door, 0.5f); });
    for (int tick = 0; tick < 4; ++tick)
    {
        client.DrawFrame(0.75);
        link.Tick();
    }
    EXPECT_GT(client.TurnedOff(0.75), 0.5f);
    client.Prediction.SetPredicted(EntityId{});
    ExpectTurnsUprightOnce(link, crossedAt);
    EXPECT_EQ(client.Interpolation.TrackedCount(), 1u) << "and it is a mirror";
    EXPECT_EQ(client.Serial(), 1u);
}

// A quantised turn is off unit length, and what a peer sends need not be near it.
TEST(MirroredRighting, ATurnThatIsNotUnitLengthLeansTheBodyAsTheUnitOneDoes)
{
    const MirroredCrossing sent{ .Entity = {},
                                 .Serial = 1,
                                 .LeanTurn = Quatf::FromPitchYawRoll(1.2f, 0.4f, -0.3f),
                                 .RotationBefore = Quatf::FromAxisAngle(Vec3d::Up(), 0.5f),
                                 .RotationAfter = Quatf::FromAxisAngle(Vec3d::Up(), 2.0f),
                                 .Tick = 3 };
    const TimedCrossing unit = TimedCrossingOf(sent, kDt);
    for (const float length : { 0.5f, 0.9995f, 1.0005f, 1.9f })
    {
        SCOPED_TRACE(length);
        MirroredCrossing scaled = sent;
        scaled.LeanTurn = sent.LeanTurn * length;
        const BodyCrossing crossing = TimedCrossingOf(scaled, kDt).Crossing;
        EXPECT_NEAR(crossing.MappingRotation.Length(), 1.0f, 1.0e-6f);
        EXPECT_LT(AngleBetween(crossing.MappingRotation, unit.Crossing.MappingRotation), 1.0e-3f);
        const PoseLean lean = LeanAfterCrossing(crossing, Transform3f::Identity(), PoseLean{});
        EXPECT_NEAR(lean.Turn.Length(), 1.0f, 1.0e-6f);
        EXPECT_LT(AngleBetween(lean.Turn, sent.LeanTurn), 1.0e-3f);
        EXPECT_EQ(lean.Offset, Vec3d::Zero());
    }
}

TEST(MirroredRighting, OneFirstDrawnAfterItCrossedStandsUpright)
{
    enum class Arrival { Joining, ComingBack, StartedOver };
    for (const Arrival arrival : { Arrival::Joining, Arrival::ComingBack, Arrival::StartedOver })
    {
        SCOPED_TRACE(static_cast<int>(arrival));
        Machines link(FloorToWall());
        Mirror& client = link.Client;
        if (arrival != Arrival::Joining)
        {
            link.TickUntilDrawn(0);
            link.Tick();
        }
        if (arrival == Arrival::ComingBack)
        {
            client.Leave();
            link.Authority.ForgetPeer();
        }
        // It crosses unseen, and is seen again while it would still be leaning.
        while (link.Authority.Serial() == 0)
            link.Authority.Tick();
        link.Authority.Tick();
        if (arrival == Arrival::StartedOver)
            client.Interpolation.Forget(client.Pawn);
        for (int tick = 0; tick < 12; ++tick)
        {
            link.Tick();
            client.DrawFrame(0.5);
            EXPECT_EQ(client.Following(), 0u) << tick;
            EXPECT_TRUE(client.StandsUpright(0.5)) << tick;
            EXPECT_TRUE(client.Lean().IsSettled()) << tick;
        }
        EXPECT_EQ(client.Serial(), 1u);

        // From here on it is seen crossing.
        link.Tick([&] { link.Authority.TickThrough(ASecondLink(), 0.5f); });
        link.TickUntilDrawn(2);
        client.DrawFrame(0.0);
        EXPECT_GT(client.TurnedOff(0.0), 0.5f);
    }
}

TEST(MirroredRighting, OnlyWhatIsDrawnDiffersFromAMirrorDrawnUpright)
{
    Machines leaning(FloorToWall());
    Machines upright(FloorToWall());
    upright.Client.Righting().Settings.Seconds = 0.0f;
    int framesLeaning = 0;
    for (int tick = 0; tick < 40; ++tick)
    {
        leaning.Tick();
        upright.Tick();
        for (Machines* link : { &leaning, &upright })
        {
            // The authority draws its own body too.
            link->Authority.RightsBodies = link == &leaning;
            (void)link->Authority.Draw(0.5);
            link->Client.DrawFrame(0.5);
        }
        EXPECT_EQ(leaning.Bytes.back(), upright.Bytes.back()) << tick;
        framesLeaning += leaning.Client.StandsUpright(0.5) ? 0 : 1;
        EXPECT_TRUE(upright.Client.StandsUpright(0.5));
        const World& a = std::as_const(leaning.Client.Entities());
        const World& b = std::as_const(upright.Client.Entities());
        const EntityId bodies[] = { leaning.Client.Pawn, upright.Client.Pawn };
        EXPECT_TRUE(SameBits(*a.TryGet<LocalTransform>(bodies[0]), *b.TryGet<LocalTransform>(bodies[1])));
        EXPECT_TRUE(SameBits(*a.TryGet<WorldTransform>(bodies[0]), *b.TryGet<WorldTransform>(bodies[1])));
        EXPECT_TRUE(SameBits(*a.TryGet<RelocationSerial>(bodies[0]), *b.TryGet<RelocationSerial>(bodies[1])));
        EXPECT_TRUE(SameBits(*a.TryGet<LookOrientation>(bodies[0]), *b.TryGet<LookOrientation>(bodies[1])));
        EXPECT_TRUE(SameBits(a.TryGet<WorldTransform>(leaning.Client.Hand)->Value,
                             b.TryGet<WorldTransform>(upright.Client.Hand)->Value));
    }
    EXPECT_GT(framesLeaning, 15);
}

TEST(MirroredRighting, TheTurnIsSentOnceAndCostsSixBytes)
{
    const ReplicationLayout layout = EngineLayout();
    const ReplicatedComponent& serial = *layout.Find(ResolveComponentTypeId<RelocationSerial>());
    ASSERT_EQ(serial.Fields.size(), 2u);
    const std::size_t mask = serial.Fields.size();
    constexpr std::size_t kCount = 8 * sizeof(RelocationSerial::Value);
    constexpr std::size_t kTurn = 4 * kNetRotationBits;
    static_assert(kTurn == 6 * 8);
    const RelocationSerial value;
    const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(&value), sizeof(value));
    EXPECT_EQ(ReplicationEncodedComponentBits(serial, bytes, 0b01, {}), mask + kCount) << "a jump after a jump";
    EXPECT_EQ(ReplicationEncodedComponentBits(serial, bytes, 0b11, {}), mask + kCount + kTurn) << "a tilted crossing";

    // Once it is acknowledged, a snapshot of the body says no more of it.
    Machines link(FloorToWall());
    link.TickUntilDrawn(1);
    link.Tick();
    const auto moving = link.Bytes.back().size();
    EXPECT_LT(moving, link.Bytes.front().size());
    std::size_t largestSinceSeeded = 0;
    for (const std::vector<std::byte>& sent : std::span(link.Bytes).subspan(1))
        largestSinceSeeded = std::max(largestSinceSeeded, sent.size());
    EXPECT_GT(largestSinceSeeded, moving) << "the one with the crossing";
}

TEST(MirroredRighting, TheTurnToldOfIsNeverOlderThanItsSerial)
{
    Traveller traveller(FloorToWall(), kAim, 5.0f);
    const auto told = [&] { return *std::as_const(traveller.Entities()).TryGet<RelocationSerial>(traveller.Pawn); };
    traveller.TickThrough(traveller.Door().AToB, 0.5f);
    EXPECT_EQ(told().Value, 1u);
    EXPECT_FALSE(KeepsOwnUp(told().LeanTurn));

    RequestTransformHistorySnap(traveller.Entities(), traveller.Pawn);
    EXPECT_EQ(told().Value, 2u);
    EXPECT_EQ(told().LeanTurn, Quatf::Identity()) << "a jump";

    traveller.Tick();
    traveller.TickThrough(ASecondLink(), 0.5f);
    ASSERT_FALSE(KeepsOwnUp(told().LeanTurn));
    traveller.TickThrough(At(Vec3d(5.0f, 0.0f, 0.0f), 40.0f), 0.5f);
    EXPECT_EQ(told().LeanTurn, Quatf::Identity()) << "an upright link";

    traveller.TickThrough(ASecondLink(), 0.5f);
    ASSERT_FALSE(KeepsOwnUp(told().LeanTurn));
    ASSERT_EQ(RelocateEntity(traveller.Entities(), traveller.Pawn, { .Mapping = ASecondLink() }).Outcome,
              RelocationOutcome::Relocated);
    EXPECT_EQ(told().LeanTurn, Quatf::Identity()) << "a body carried whole";
}

namespace
{
    // The body and the view of it as a client draws them, in the axes of the one who crosses.
    struct Watched
    {
        std::uint32_t Serial = 0;
        Transform3f Body;
        Transform3f Hand;
        Transform3f ViewOffBody;
        bool Leaning = false;
    };

    std::vector<Watched> WatchACrossing(const Passage& passage, const Quatf& stands)
    {
        // Part of the way through a tick at every passage's speed, so rounding never picks the tick it crosses in.
        Machines link(Turned(passage, stands), 1.03f, stands);
        Mirror& client = link.Client;
        const GravityFrame frame{ stands };
        const auto inFrame = [&](const Transform3f& pose) {
            return Transform3f{ WorldToFrame(frame, pose.Position), WorldToFrame(frame, pose.Rotation), Vec3d::One() };
        };
        link.TickUntilDrawn(0);
        std::vector<Watched> watched;
        for (int tick = 0; tick < 60; ++tick, link.Tick())
            for (const double alpha : kFrames)
            {
                client.DrawFrame(alpha);
                watched.push_back({ .Serial = client.Serial(),
                                    .Body = inFrame(client.Drawn(client.Pawn, alpha)),
                                    .Hand = inFrame(client.Drawn(client.Hand, alpha)),
                                    .ViewOffBody = inFrame(client.ViewOffBody(alpha)),
                                    .Leaning = !client.StandsUpright(alpha) });
            }
        return watched;
    }

    // Each scene's body on either side and its lean are rounded for the wire along other axes.
    void ExpectWatchedAlike(const Passage& passage, const Quatf& stands)
    {
        constexpr float kApart = 4.0f * kWireRadians;
        const std::vector<Watched> floor = WatchACrossing(passage, Quatf::Identity());
        const std::vector<Watched> wall = WatchACrossing(passage, stands);
        ASSERT_EQ(floor.back().Serial, 1u);
        for (std::size_t frame = 0; frame < floor.size(); ++frame)
        {
            SCOPED_TRACE(frame);
            ASSERT_EQ(wall[frame].Serial, floor[frame].Serial);
            ASSERT_EQ(wall[frame].Leaning, floor[frame].Leaning);
            ExpectSameView(wall[frame].Body, floor[frame].Body, 0.01f, kApart);
            ExpectSameView(wall[frame].Hand, floor[frame].Hand, 0.01f, kApart);
            ExpectSameView(wall[frame].ViewOffBody, floor[frame].ViewOffBody, 0.01f, kApart);
            ASSERT_FALSE(::testing::Test::HasFailure());
        }
    }
}

TEST(MirroredRighting, OneOnAWallIsSeenToRightItselfAboutItsOwnUp)
{
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        const Quatf stands = *CanonicalGravityFrame(turn.Rotation);
        for (const Passage& passage : TiltedShortOfAHalfTurn())
        {
            SCOPED_TRACE(::testing::Message() << turn.Name << ", " << passage);
            ASSERT_NO_FATAL_FAILURE(ExpectWatchedAlike(passage, stands));
        }
        SCOPED_TRACE(turn.Name + ", an ordinary doorway");
        ASSERT_NO_FATAL_FAILURE(ExpectWatchedAlike(Turned(WallToWall(), stands.Conjugate()), stands));
    }
}
