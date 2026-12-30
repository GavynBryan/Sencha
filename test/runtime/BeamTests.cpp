#include <gtest/gtest.h>

#include "AttachmentFixture.h"
#include "GeneratedVerbCall.h"

#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <beam/BeamVerbs.h>
#include <beam/Beams.h>
#include <ecs/PartitionFollowers.h>
#include <particles/ParticleRuntime.h>
#include <span/Span.h>
#include <time/SimClock.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace attach_test;

namespace
{
struct Beams : ::testing::Test, AttachFixture
{
    VerbRegistry Registry;
    VerbDispatcher Verbs{ Registry };
    FixedSimulationLoop Clock{ 1.0 / 60.0 };
    std::optional<BeamOperations> Operations;
    LeaseOwner Holder;
    AuthoredValue WithoutSocket;

    Beams()
    {
        Entities.AddResource<BeamState>(Entities);
        Operations.emplace(Entities, Clock, Verbs);
        Holder = { .Entity = Body, .Key = 9 };
    }

    static AuthoredValue Point(const Vec3d& at)
    {
        return AuthoredValue::Vector({ .Components = { at.X, at.Y, at.Z, 0.0 }, .Length = 3 });
    }

    // vfx.beam_hold from the body's hand, ending as `end` says.
    VerbAdmission Hold(LeaseStep step, std::string_view follows, const AuthoredValue& point = {},
                       const AuthoredValue& target = {}, float range = 30.0f, EntityId from = {}, float bend = 0.0f)
    {
        AuthoredArguments arguments(15);
        arguments.Set(0, AuthoredValue::Entity(from.IsValid() ? from : Body));
        arguments.Set(1, AuthoredValue::Asset(AssetRef{ AssetType::StaticMesh, "asset://meshes/prop.smesh" }));
        arguments.Set(2, AuthoredValue::Asset(AssetRef{ AssetType::Material, "asset://materials/prop.smat" }));
        arguments.Set(3, AuthoredValue::Enum(std::string(follows)));
        arguments.Set(4, point);
        arguments.Set(5, target);
        arguments.Set(6, AuthoredValue::Float(range));
        arguments.Set(7, AuthoredValue::String("hand_r"));
        arguments.Set(9, WithoutSocket);
        arguments.Set(10, AuthoredValue::Float(0.1));
        arguments.Set(12, AuthoredValue::Float(0.0));
        arguments.Set(13, AuthoredValue::Float(0.0));
        arguments.Set(14, AuthoredValue::Float(bend));
        VerbInvocation call;
        call.Arguments = step == LeaseStep::Release ? nullptr : &arguments;
        call.Step = step;
        call.Owner = Holder;
        return CallGeneratedVerb(*Operations, AuthoredApiDefinition<BeamOperations>::Name_Hold, call).Status;
    }

    VerbAdmission Timed(const Vec3d& to, float seconds, EntityId from = {}, bool startStays = false,
                        float drawIn = 0.0f)
    {
        AuthoredArguments arguments(12);
        arguments.Set(0, AuthoredValue::Entity(from.IsValid() ? from : Body));
        arguments.Set(1, Point(to));
        arguments.Set(2, AuthoredValue::Asset(AssetRef{ AssetType::StaticMesh, "asset://meshes/prop.smesh" }));
        arguments.Set(3, AuthoredValue::Asset(AssetRef{ AssetType::Material, "asset://materials/prop.smat" }));
        arguments.Set(7, AuthoredValue::Float(0.1));
        arguments.Set(8, AuthoredValue::Float(seconds));
        arguments.Set(9, AuthoredValue::Float(0.0));
        arguments.Set(10, AuthoredValue::Bool(startStays));
        arguments.Set(11, AuthoredValue::Float(drawIn));
        VerbInvocation call;
        call.Arguments = &arguments;
        return CallGeneratedVerb(*Operations, AuthoredApiDefinition<BeamOperations>::Name_Beam, call).Status;
    }

    void Frame()
    {
        PlaceAttachments(Entities, 1.0);
        PlaceBeams(Entities, Clock, 1.0);
        PlaceSpans(Entities, 1.0);
    }

    void Ticks(int count)
    {
        for (int i = 0; i < count; ++i)
        {
            (void)Clock.BeginFixedTick();
            Clock.EndFixedTick();
        }
    }

    // A beam held by Holder from `from` to five metres in front, with an end effect, shown
    // through the state: a verb finds its effect in data assets this World has none of.
    BeamResult HoldWithEndEffect(EntityId from, const EffectEnvelope& envelope = {})
    {
        const BeamSpec spec{ .From = from,
                             .To = { .Anchor = SpanAnchor::Point, .Offset = Vec3d(0.0f, 0.0f, -5.0f) },
                             .Mesh = { AssetType::StaticMesh, "asset://meshes/prop.smesh" },
                             .Material = { AssetType::Material, "asset://materials/prop.smat" },
                             .EndEffect = DataAssetHandle{ .Index = 1, .Generation = 1 } };
        return Entities.GetResource<BeamState>().Show(
            Entities, spec, EffectTiming::Held(envelope, Clock.GetTickIndex(), Holder));
    }

    [[nodiscard]] std::size_t Attached(StoragePartitionId partition) const
    {
        std::size_t count = 0;
        const World& reader = Entities;
        reader.ForEachComponent<Attachment>([&](EntityId entity, const Attachment&) {
            count += reader.GetEntityPartition(entity) == partition ? 1u : 0u;
        });
        return count;
    }

    [[nodiscard]] std::size_t Shown() const { return Entities.GetResource<BeamState>().Count(); }

    [[nodiscard]] EntityId Drawn() const
    {
        EntityId found;
        const World& reader = Entities;
        reader.ForEachComponent<SpanEnds>([&](EntityId entity, const SpanEnds&) { found = entity; });
        return found;
    }

    // Where the drawn pieces of the World's beams begin and end, from the first.
    [[nodiscard]] std::vector<std::pair<Vec3d, Vec3d>> DrawnPieces() const
    {
        std::vector<std::pair<Vec3d, Vec3d>> pieces;
        const World& reader = Entities;
        reader.ForEachComponent<SpanEnds>([&](EntityId, const SpanEnds& ends) {
            if (ends.To.Anchor != SpanAnchor::None)
                pieces.emplace_back(ends.From.Offset, ends.To.Offset);
        });
        return pieces;
    }

    // Where the hand's socket is at bind: the hand two up, the socket half a metre along +Z.
    static Vec3d Hand() { return Vec3d(0.0f, 2.0f, 0.5f); }
};
} // namespace

TEST_F(Beams, AHeldBeamRunsFromItsSocketToItsPointAndMovesThereWithoutStartingAgain)
{
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Hand() + Vec3d(0.0f, 0.0f, -5.0f))), VerbAdmission::Accepted);
    Frame();
    const EntityId drawn = Drawn();
    ASSERT_TRUE(drawn.IsValid());
    EXPECT_NEAR(Local(drawn).Scale.Z, 5.0f, 1.0e-4f);
    EXPECT_NEAR(Local(drawn).Scale.X, 0.1f, 1.0e-6f) << "as wide as it was told";

    ASSERT_EQ(Hold(LeaseStep::Update, "point", Point(Hand() + Vec3d(0.0f, 0.0f, -8.0f))), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(Drawn(), drawn) << "the same beam, moved";
    EXPECT_NEAR(Local(drawn).Scale.Z, 8.0f, 1.0e-4f);
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Hand() + Vec3d(0.0f, 0.0f, -8.0f))), VerbAdmission::Accepted);
    EXPECT_EQ(Shown(), 1u) << "acquired again, as a replay does, it is still one beam";
}

TEST_F(Beams, ABentBeamLeavesAlongTheAimAndComesRoundToItsEnd)
{
    const Vec3d aside(6.0f, 0.0f, -8.0f);
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(aside), {}, 30.0f, {}, 0.5f), VerbAdmission::Accepted);
    Frame();
    const auto pieces = DrawnPieces();
    ASSERT_EQ(pieces.size(), kBentBeamPieces);
    EXPECT_NEAR((pieces.front().first - Hand()).Magnitude(), 0.0f, 1e-4f);
    EXPECT_NEAR((pieces.back().second - aside).Magnitude(), 0.0f, 1e-3f);
    for (std::size_t i = 1; i < pieces.size(); ++i)
        EXPECT_NEAR((pieces[i].first - pieces[i - 1].second).Magnitude(), 0.0f, 1e-5f) << "unbroken at " << i;
    const Vec3d aimed = (Vec3d(0.0f, 0.0f, -aside.Magnitude()) - Hand()).Normalized();
    const Vec3d straight = (aside - Hand()).Normalized();
    const Vec3d leaves = (pieces.front().second - pieces.front().first).Normalized();
    EXPECT_GT(leaves.Dot(aimed), leaves.Dot(straight));
}

TEST_F(Beams, ABentBeamIsStraightWhenTheAimIsOnItsEndHoweverNear)
{
    for (const float reach : { 0.6f, 2.0f, 25.0f })
    {
        const Vec3d end(0.0f, 0.0f, -reach);
        ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(end), {}, 30.0f, {}, 0.5f), VerbAdmission::Accepted);
        Frame();
        const Vec3d straight = (end - Hand()).Normalized();
        for (const auto& [from, to] : DrawnPieces())
            EXPECT_NEAR((to - from).Normalized().Dot(straight), 1.0f, 1e-4f) << reach << " m";
    }
}

TEST_F(Beams, AHeldBeamThatStartsToBendGoesOnAsTheSameBeamAndTakesAllItsPiecesWithIt)
{
    const Vec3d aside(6.0f, 0.0f, -8.0f);
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(aside)), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(DrawnPieces().size(), 1u);
    ASSERT_EQ(Hold(LeaseStep::Update, "point", Point(aside), {}, 30.0f, {}, 0.5f), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(DrawnPieces().size(), kBentBeamPieces);
    ASSERT_EQ(Hold(LeaseStep::Update, "point", Point(aside)), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(DrawnPieces().size(), 1u);
    EXPECT_EQ(Shown(), 1u);
    ASSERT_EQ(Hold(LeaseStep::Release, "point"), VerbAdmission::Accepted);
    Ticks(1);
    Frame();
    EXPECT_EQ(Shown(), 0u);
    EXPECT_FALSE(Drawn().IsValid());
}

TEST_F(Beams, AHeldBeamEndsAtATargetOrAlongItsStartsAim)
{
    const EntityId target = Entities.CreateEntity(kZone);
    const Transform3f at(Vec3d(3.0f, 2.0f, 0.5f), Quatf::Identity(), Vec3d::One());
    (void)ComponentStorageTraits<LocalTransform>::Add(Entities, target, LocalTransform{ at });
    ASSERT_EQ(Hold(LeaseStep::Acquire, "target", {}, AuthoredValue::Entity(target)), VerbAdmission::Accepted);
    Frame();
    EXPECT_NEAR(Local(Drawn()).Scale.Z, 3.0f, 1.0e-4f);

    ASSERT_EQ(Hold(LeaseStep::Update, "aim", {}, {}, 7.0f), VerbAdmission::Accepted);
    Frame();
    EXPECT_NEAR(Local(Drawn()).Scale.Z, (Vec3d(0.0f, 0.0f, -7.0f) - Hand()).Magnitude(), 1.0e-4f)
        << "seven metres along the body's aim, from its origin";

    EXPECT_EQ(Hold(LeaseStep::Update, "target"), VerbAdmission::InvalidArguments) << "a target end names no target";
}

// As through a view model: it starts there, is not hidden with the body, and goes on
// from the body when the stand-in is gone.
TEST_F(Beams, AHeldBeamStartsAtTheStandInsSocketAndAtTheBodysOnceThatIsGone)
{
    const EntityId standIn = MakeBody(kElsewhere);
    Entities.TryGet<LocalTransform>(standIn)->Value.Position = Vec3d(0.0f, 10.0f, 0.0f);
    Entities.AddComponent<SocketStandIn>(Body, SocketStandIn{ standIn });
    const Vec3d end = Hand() + Vec3d(0.0f, 0.0f, -5.0f);
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(end)), VerbAdmission::Accepted);
    Frame();
    (void)DispatchPartitionMoves(Entities);
    const EntityId drawn = Drawn();
    EXPECT_NEAR(Local(drawn).Scale.Z, Vec3d(0.0f, 10.0f, 5.0f).Magnitude(), 1.0e-4f);
    EXPECT_EQ(std::as_const(Entities).TryGet<PresentedWith>(drawn)->Root, standIn);
    EXPECT_EQ(Entities.GetEntityPartition(drawn), kElsewhere);

    Entities.DestroyEntity(standIn);
    Frame();
    (void)DispatchPartitionMoves(Entities);
    EXPECT_EQ(Drawn(), drawn) << "the same beam";
    EXPECT_NEAR(Local(drawn).Scale.Z, 5.0f, 1.0e-4f);
    EXPECT_EQ(std::as_const(Entities).TryGet<PresentedWith>(drawn)->Root, Body);
    EXPECT_EQ(Entities.GetEntityPartition(drawn), kZone);
}

TEST_F(Beams, ABeamFromAStartWithoutTheSocketStartsWhereItIsToldForThatOrIsNotShown)
{
    const EntityId bare = Entities.CreateEntity(kZone);
    (void)ComponentStorageTraits<LocalTransform>::Add(Entities, bare, LocalTransform{});
    const AuthoredValue end = Point(Vec3d(0.0f, 1.0f, -4.0f));
    EXPECT_EQ(Hold(LeaseStep::Acquire, "point", end, {}, 30.0f, bare), VerbAdmission::Refused);
    WithoutSocket = Point(Vec3d(0.0f, 1.0f, 0.0f));
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", end, {}, 30.0f, bare), VerbAdmission::Accepted);
    Frame();
    EXPECT_NEAR(Local(Drawn()).Scale.Z, 4.0f, 1.0e-4f);
}

// What stands without the socket is mounted at its origin, and is asked for the socket again each time.
TEST_F(Beams, AHeldBeamToldWhereToStartWithoutTheSocketGoesToTheSocketOnceAStandInHasIt)
{
    const EntityId bare = Entities.CreateEntity(kZone);
    (void)ComponentStorageTraits<LocalTransform>::Add(Entities, bare, LocalTransform{});
    WithoutSocket = Point(Vec3d(0.0f, 1.0f, 0.0f));
    const AuthoredValue end = Point(Hand() + Vec3d(0.0f, 0.0f, -5.0f));
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", end, {}, 30.0f, bare), VerbAdmission::Accepted);
    Frame();
    Entities.AddComponent<SocketStandIn>(bare, SocketStandIn{ MakeBody(kZone) });
    ASSERT_EQ(Hold(LeaseStep::Update, "point", end, {}, 30.0f, bare), VerbAdmission::Accepted);
    Frame();
    EXPECT_NEAR(Local(Drawn()).Scale.Z, 5.0f, 1.0e-4f) << "from the stand-in's hand";
    EXPECT_EQ(Shown(), 1u);
}

TEST_F(Beams, ABeamGoesWhenLetGoWhenItsHolderGoesAndWhenItsTimeIsUp)
{
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Vec3d(0.0f, 0.0f, -5.0f))), VerbAdmission::Accepted);
    Frame();
    const EntityId drawn = Drawn();
    ASSERT_EQ(Hold(LeaseStep::Release, "point"), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(Shown(), 0u);
    EXPECT_FALSE(Entities.IsAlive(drawn)) << "its owner ends what it drew with";

    ASSERT_EQ(Timed(Vec3d(0.0f, 0.0f, -5.0f), 0.1f), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(Shown(), 1u);
    Ticks(7);
    Frame();
    EXPECT_EQ(Shown(), 0u) << "a tenth of a second is six ticks";

    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Vec3d(0.0f, 0.0f, -5.0f))), VerbAdmission::Accepted);
    Frame();
    Entities.DestroyEntity(Body);
    Frame();
    Frame();
    EXPECT_EQ(Shown(), 0u) << "its holder, which it starts at, is gone";
}

TEST_F(Beams, ABeamWhoseStartStaysIsLeftInTheWorldAndDrawsInToItsEnd)
{
    const Vec3d start = Entities.TryGet<WorldTransform>(Body)->Value.Position;
    const Vec3d end = start + Vec3d(0.0f, 0.0f, -8.0f);
    const auto from = [&] { return Entities.TryGet<SpanEnds>(Drawn())->From.Offset; };
    ASSERT_EQ(Timed(end, 0.2f, {}, true, 0.1f), VerbAdmission::Accepted);
    Frame();
    EXPECT_LT((from() - start).Magnitude(), 1e-4f);

    const Vec3d moved(3.0f, 0.0f, 0.0f);
    Entities.TryGet<LocalTransform>(Body)->Value.Position += moved;
    Entities.TryGet<WorldTransform>(Body)->Value.Position += moved;
    Ticks(6);
    Frame();
    EXPECT_LT((from() - start).Magnitude(), 1e-4f);

    float left = 8.0f;
    for (int tick = 7; tick < 12; ++tick)
    {
        Ticks(1);
        Frame();
        const float now = (end - from()).Magnitude();
        EXPECT_LT(now, left) << tick;
        EXPECT_NEAR(from().X, start.X, 1e-4f) << "along its own line";
        left = now;
    }
    EXPECT_LT(left, 4.0f);
    EXPECT_LT((Entities.TryGet<SpanEnds>(Drawn())->To.Offset - end).Magnitude(), 1e-4f);
    Ticks(2);
    Frame();
    EXPECT_EQ(Shown(), 0u);

    ASSERT_EQ(Timed(end, 0.2f), VerbAdmission::Accepted);
    Frame();
    EXPECT_LT((from() - (start + moved)).Magnitude(), 1e-4f);
    Entities.TryGet<LocalTransform>(Body)->Value.Position += moved;
    Entities.TryGet<WorldTransform>(Body)->Value.Position += moved;
    Frame();
    EXPECT_LT((from() - (start + moved + moved)).Magnitude(), 1e-4f);
    EXPECT_EQ(Timed(end, 0.2f, {}, true, 0.3f), VerbAdmission::InvalidArguments) << "longer than it shows";
}

TEST_F(Beams, ABeamFadingOutLeavesTheEndEffectOfTheOneThatTookItsPlace)
{
    const ParticleRuntime& particles = Entities.AddResource<ParticleRuntime>();
    const EffectEnvelope fading{ .Release = 0.5f };
    ASSERT_EQ(HoldWithEndEffect(Body, fading), BeamResult::Shown);
    Frame();
    // Let go, then held again by the same holder, as a phase that ends and one that begins.
    Entities.GetResource<BeamState>().Release(Holder, Clock.GetTickIndex(), Clock.GetFixedDt());
    ASSERT_EQ(HoldWithEndEffect(Body, fading), BeamResult::Shown);
    EXPECT_EQ(Shown(), 2u) << "the first fades while the second shows";
    EXPECT_EQ(particles.PendingRequests(), 2u);

    Ticks(60);
    Frame();
    EXPECT_EQ(Shown(), 1u) << "the first has faded";
    EXPECT_EQ(particles.PendingRequests(), 1u) << "ending the first ends its own end effect, not the second's";
}

TEST_F(Beams, ABeamsEntitiesGoWithItsStartIntoAnotherPartitionAndOutliveTheZoneItLeft)
{
    (void)Entities.AddResource<ParticleRuntime>();
    ASSERT_EQ(HoldWithEndEffect(Body), BeamResult::Shown);
    Frame();
    EXPECT_EQ(Attached(kZone), 3u) << "its anchor, its mesh and its end";

    ASSERT_TRUE(Entities.MoveEntityToPartition(Body, kElsewhere));
    (void)DispatchPartitionMoves(Entities);
    EXPECT_EQ(Attached(kElsewhere), 3u) << "all three follow the start";
    (void)Entities.DestroyPartition(kZone);
    Frame();
    EXPECT_EQ(Shown(), 1u) << "the zone it left unloading takes nothing of it";
}

// A held one is on its start (SENCHA_TARGET), so one whose start is not here waits for it, as a client
// told of a hold does.
TEST_F(Beams, ABeamFromAStartThatIsGoneIsNotShownAndMakesNothing)
{
    const EntityId gone = MakeBody(kZone);
    Entities.DestroyEntity(gone);
    EXPECT_EQ(Timed(Vec3d(0.0f, 0.0f, -5.0f), 0.1f, gone), VerbAdmission::Refused);
    EXPECT_EQ(Hold(LeaseStep::Acquire, "point", Point(Vec3d(0.0f, 0.0f, -5.0f)), {}, 30.0f, gone),
              VerbAdmission::UnresolvedReference);
    EXPECT_EQ(Shown(), 0u);
    EXPECT_EQ(Attached(kZone), 0u);
}

TEST_F(Beams, AHeldBeamMovedToAnotherStartLastsAsLongAsThatStart)
{
    Holder = { .Entity = Entities.CreateEntity(kZone), .Key = 9 };
    const EntityId other = MakeBody(kZone);
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Vec3d(0.0f, 0.0f, -5.0f))), VerbAdmission::Accepted);
    ASSERT_EQ(Hold(LeaseStep::Update, "point", Point(Vec3d(0.0f, 0.0f, -5.0f)), {}, 30.0f, other),
              VerbAdmission::Accepted);
    Frame();
    Entities.DestroyEntity(Body);
    Frame();
    Frame();
    EXPECT_EQ(Shown(), 1u) << "the start it left is gone, not the one it has";
    Entities.DestroyEntity(other);
    Frame();
    Frame();
    EXPECT_EQ(Shown(), 0u);
}

TEST_F(Beams, PastTheMostBeamsANewOneIsRefusedAndCounted)
{
    for (std::size_t i = 0; i < kMostBeams; ++i)
        ASSERT_EQ(Timed(Vec3d(0.0f, 0.0f, -5.0f), 1.0f), VerbAdmission::Accepted);
    EXPECT_EQ(Timed(Vec3d(0.0f, 0.0f, -5.0f), 1.0f), VerbAdmission::QueueFull);
    EXPECT_EQ(Entities.GetResource<BeamState>().Overflowed(), 1u);
}

TEST(BeamsUnpresented, AMachineThatPresentsNothingShowsNoBeam)
{
    AttachFixture fixture(false);
    VerbRegistry registry;
    VerbDispatcher verbs(registry);
    FixedSimulationLoop clock(1.0 / 60.0);
    fixture.Entities.AddResource<BeamState>(fixture.Entities);
    BeamOperations operations(fixture.Entities, clock, verbs);
    AuthoredArguments arguments(12);
    arguments.Set(0, AuthoredValue::Entity(fixture.Body));
    arguments.Set(1, AuthoredValue::Vector({ .Components = { 0.0, 0.0, -5.0, 0.0 }, .Length = 3 }));
    arguments.Set(2, AuthoredValue::Asset(AssetRef{ AssetType::StaticMesh, "asset://meshes/prop.smesh" }));
    arguments.Set(3, AuthoredValue::Asset(AssetRef{ AssetType::Material, "asset://materials/prop.smat" }));
    arguments.Set(7, AuthoredValue::Float(0.1));
    arguments.Set(8, AuthoredValue::Float(0.1));
    arguments.Set(9, AuthoredValue::Float(0.0));
    arguments.Set(10, AuthoredValue::Bool(false));
    arguments.Set(11, AuthoredValue::Float(0.0));
    VerbInvocation call;
    call.Arguments = &arguments;
    EXPECT_EQ(CallGeneratedVerb(operations, AuthoredApiDefinition<BeamOperations>::Name_Beam, call).Status,
              VerbAdmission::Unavailable);
}
