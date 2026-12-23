// A drawn body that a tilted link stood up is drawn first as the link carried it, then turns
// upright: docs/gameplay/relocation.md, "Righting a body".

#include "../support/CapturedLog.h"
#include "../support/TiltedLinkTraveller.h"

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/PresentationPhase.h>
#include <core/config/EngineConfig.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformPropagation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>

using namespace tilted_link_traveller;

namespace
{
constexpr float kRightingSeconds = 0.3f;
constexpr int kFramesPerTick = 8;
constexpr AimAngles kAim{ 0.4f, -0.3f };

Transform3f Drawn(Traveller& traveller, double alpha)
{
    return PresentationPoseOf(traveller.Entities(), traveller.Pawn, alpha);
}

Transform3f Placed(Traveller& traveller, double alpha)
{
    return PlacedPoseOf(traveller.Entities(), traveller.Pawn, alpha);
}

const WorldTransformHistory& HistoryOf(Traveller& traveller)
{
    return *std::as_const(traveller.Entities()).TryGet<WorldTransformHistory>(traveller.Pawn);
}

float TurnedOff(Traveller& traveller, double alpha)
{
    return AngleBetween(Drawn(traveller, alpha).Rotation, Placed(traveller, alpha).Rotation);
}

std::size_t FollowerCount(Traveller& traveller)
{
    const PresentationLeans* leans = std::as_const(traveller.Entities()).TryGetResource<PresentationLeans>();
    return leans != nullptr ? leans->FollowerCount() : 0;
}

// One that has crossed floor to wall and been drawn leaning.
struct LeaningTraveller : Traveller
{
    LeaningTraveller()
        : Traveller(FloorToWall(), kAim, 0.31f)
    {
        TickUntilCrossed();
        Tick();
        (void)Draw(0.5);
        EXPECT_GT(TurnedOff(*this, 0.5), 0.5f);
        EXPECT_EQ(FollowerCount(*this), 1u);
    }
};

const Transform3f& PlacedAt(const World& world, EntityId entity) { return world.TryGet<WorldTransform>(entity)->Value; }

template <typename T>
bool SameBits(const T& a, const T& b)
{
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}
// Extracts frames as the engine does, and keeps where extraction found each of `Watched`.
class ExtractedFrames
{
public:
    explicit ExtractedFrames(std::vector<EntityId> watched)
        : Seen(Schedule.Register<Witness>())
    {
        Seen.Watched = std::move(watched);
        Schedule.Init();
    }

    void Extract(World& world, const StoragePartitionSet& partitions, double alpha)
    {
        RenderExtractContext extract{ .Config = Config,
                                      .Runtime = Runtime,
                                      .Presentation = { .DeltaSeconds = kDt, .Alpha = alpha },
                                      .Entities = world,
                                      .Partitions = partitions };
        RunExtractionPhase(Schedule, extract);
    }

    [[nodiscard]] const Transform3f& FoundAt(std::size_t watched) const { return Seen.Found[watched]; }

private:
    struct Witness
    {
        std::vector<EntityId> Watched;
        std::vector<Transform3f> Found;

        void ExtractRender(RenderExtractContext& ctx)
        {
            Found.clear();
            for (const EntityId entity : Watched)
                Found.push_back(PlacedAt(ctx.Entities, entity));
        }
    };

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    EngineSchedule Schedule;
    Witness& Seen;
};
} // namespace

TEST(BodyRighting, TheFirstPosePastATiltedLinkIsTheOneTheLinkCarried)
{
    for (const Passage& passage : Tilted())
        for (const AimAngles& aim : kAims)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            Traveller traveller(passage, aim, 0.31f);
            traveller.TickUntilCrossed();
            const double before = traveller.CrossedAt() - 1.0e-3;
            const double after = traveller.CrossedAt() + 1.0e-3;

            (void)traveller.Draw(before);
            const Transform3f last = Drawn(traveller, before);
            EXPECT_TRUE(SameBits(last, Placed(traveller, before))) << "not drawn past it yet, so not leaning";
            (void)traveller.Draw(after);
            const Transform3f first = Drawn(traveller, after);
            ExpectSameView(traveller.Door().AToB * last, first, 2.0e-3f, 2.0e-3f);
            EXPECT_TRUE(KeepsWorldUp(Placed(traveller, after).Rotation));
        }
}

TEST(BodyRighting, ItTurnsUprightWithoutTurningBackAndEndsOnTheUprightPoseExactly)
{
    for (const Passage& passage : Tilted())
    {
        SCOPED_TRACE(passage);
        Traveller traveller(passage, kAim, 0.31f);
        traveller.TickUntilCrossed();
        const double crossedAt = (static_cast<double>(traveller.Ticks) + traveller.CrossedAt()) * kDt;
        float left = 4.0f;
        bool ended = false;
        for (int tick = 0; tick < 24; ++tick, traveller.Tick())
            for (int frame = 0; frame < kFramesPerTick; ++frame)
            {
                const double alpha = (frame + 0.5) / kFramesPerTick;
                (void)traveller.Draw(alpha);
                const double since = traveller.Clock(alpha).Seconds() - crossedAt;
                if (since <= 0.0)
                    continue;
                const float turn = TurnedOff(traveller, alpha);
                EXPECT_LE(turn, left + 1.0e-3f) << since;
                left = turn;
                ended = since >= kRightingSeconds;
                EXPECT_EQ(SameBits(Drawn(traveller, alpha), Placed(traveller, alpha)), ended) << since;
            }
        EXPECT_TRUE(ended);
        EXPECT_EQ(HistoryOf(traveller).Stance, DrawnStance::Upright);
        EXPECT_EQ(FollowerCount(traveller), 0u);
    }
}

TEST(BodyRighting, WhatStandingUpMovedTheBodyByIsEasedToo)
{
    Traveller traveller(FloorToWall(), kAim, 5.0f);
    const Vec3d shift(0.3f, 0.6f, -0.2f);
    const Transform3f mapping = traveller.Door().AToB;
    traveller.TickThrough(mapping, 0.4f, shift);
    (void)traveller.Draw(0.399);
    const Transform3f last = Drawn(traveller, 0.399);
    (void)traveller.Draw(0.401);
    ExpectSameView(mapping * last, Drawn(traveller, 0.401), 2.0e-3f, 2.0e-3f);

    // As far as the body goes in a frame, and what the steepest of the curve makes of the shift in one.
    const float mostMoved = FloorToWall().Speed * kDt / kFramesPerTick
        + 1.5f * shift.Magnitude() * kDt / kRightingSeconds / kFramesPerTick + 1.0e-3f;
    std::vector<Vec3d> drawn;
    for (int tick = 0; tick < 24; ++tick, traveller.Tick())
        for (int frame = tick == 0 ? kFramesPerTick / 2 : 0; frame < kFramesPerTick; ++frame)
        {
            const double alpha = (frame + 0.5) / kFramesPerTick;
            (void)traveller.Draw(alpha);
            drawn.push_back(Drawn(traveller, alpha).Position);
        }
    for (std::size_t frame = 1; frame < drawn.size(); ++frame)
        EXPECT_LT((drawn[frame] - drawn[frame - 1]).Magnitude(), mostMoved) << frame;
}

TEST(BodyRighting, ASecondTiltedCrossingGoesOnFromWhatIsDrawn)
{
    LeaningTraveller traveller;
    const Transform3f second = Aperture(Vec3d(7.0f, 3.0f, -2.0f), 70.0f, 25.0f, 15.0f);
    traveller.TickThrough(second, 0.5f);
    (void)traveller.Draw(0.499);
    EXPECT_GT(TurnedOff(traveller, 0.499), 0.5f) << "still leaning from the first";
    const Transform3f last = Drawn(traveller, 0.499);
    (void)traveller.Draw(0.501);
    ExpectSameView(second * last, Drawn(traveller, 0.501), 2.0e-3f, 2.0e-3f);
}

TEST(BodyRighting, TheViewOfALeaningBodysCameraIsTheOneOfAnUprightBody)
{
    for (const Passage& passage : Tilted())
        for (const AimAngles& aim : kAims)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            Traveller leaning(passage, aim, 0.31f);
            Traveller upright(passage, aim, 0.31f);
            upright.RightsBodies = false;
            for (int tick = 0; tick < 24; ++tick)
            {
                leaning.Tick();
                upright.Tick();
                for (const double alpha : { 0.1, 0.45, 0.9 })
                    EXPECT_TRUE(SameBits(leaning.Draw(alpha).Pose, upright.Draw(alpha).Pose)) << tick << "+" << alpha;
            }
        }
}

TEST(BodyRighting, WhatIsHeldInTheViewStaysInIt)
{
    LeaningTraveller traveller;
    World& world = traveller.Entities();
    const Transform3f local{ Vec3d(0.2f, -0.2f, -0.5f), Quatf::Identity(), Vec3d::One() };
    const EntityId held = HangOn(world, traveller.Camera, local);
    world.AddComponent(held, InheritsPresentationOffset{});
    traveller.Tick();
    const PresentedView view = traveller.Draw(0.5);
    world.AddComponent(traveller.Camera, PresentationOffset{ view.Offset });
    world.AdvanceFrame();
    ExtractedFrames frames({ held });
    frames.Extract(world, traveller.Partitions, 0.5);
    ExpectSameView(frames.FoundAt(0), view.Pose * local, 1.0e-4f, 1.0e-3f);
    ExpectSameView(PlacedAt(world, held), view.Pose * local, 1.0e-4f, 1.0e-3f);
}

// Two of them, one drawn leaning: after every frame each holds the same bits where a tick could read.
TEST(BodyRighting, NothingATickReadsDiffersFromABodyDrawnUpright)
{
    Traveller leaning(FloorToWall(), kAim, 0.31f);
    Traveller upright(FloorToWall(), kAim, 0.31f);
    std::vector<EntityId> parts[2];
    int side = 0;
    for (Traveller* traveller : { &leaning, &upright })
    {
        World& world = traveller->Entities();
        const EntityId hand = HangOn(world, traveller->Pawn, At(Vec3d(0.4f, 0.2f, -0.3f), 20.0f));
        const EntityId tip = HangOn(world, hand, At(Vec3d(0.0f, 0.0f, -0.6f)));
        // One with a history of its own, and what hangs from it.
        const EntityId pack = HangOn(world, traveller->Pawn, At(Vec3d(0.0f, 0.3f, 0.3f)));
        world.AddComponent(pack, WorldTransformHistory{});
        const EntityId strap = HangOn(world, pack, At(Vec3d(0.0f, 0.1f, 0.1f)));
        parts[side++] = { traveller->Pawn, traveller->Camera, hand, tip, pack, strap };
    }
    constexpr std::size_t kTip = 3;
    ExtractedFrames leaningFrames(parts[0]);
    ExtractedFrames uprightFrames(parts[1]);

    int framesLeaning = 0;
    for (int tick = 0; tick < 24; ++tick)
        for (const double alpha : { 0.2, 0.7 })
        {
            for (Traveller* traveller : { &leaning, &upright })
            {
                World& world = traveller->Entities();
                if (alpha == 0.2)
                {
                    // Nothing moves the body from here on, so no tick writes over what the frame left.
                    if (tick == 12)
                        traveller->Velocity = Vec3d::Zero();
                    PropagateTransforms(world, traveller->Partitions, TransformPropagationDomain::Simulation);
                    traveller->Tick();
                }
                traveller->RightsBodies = traveller == &leaning;
                traveller->RightBody(alpha);
                world.AdvanceFrame();
                (traveller == &leaning ? leaningFrames : uprightFrames).Extract(world, traveller->Partitions, alpha);
                ClearFrameRelocations(world);
            }
            const bool isLeaning = !HistoryOf(leaning).Lean.IsSettled();
            framesLeaning += isLeaning ? 1 : 0;
            if (isLeaning)
            {
                EXPECT_FALSE(SameBits(leaningFrames.FoundAt(kTip), uprightFrames.FoundAt(kTip)))
                    << "drawn with the body";
            }
            for (std::size_t part = 0; part < parts[0].size(); ++part)
            {
                const World& a = leaning.Entities();
                const World& b = upright.Entities();
                EXPECT_TRUE(SameBits(PlacedAt(a, parts[0][part]), PlacedAt(b, parts[1][part]))) << tick << " " << part;
                EXPECT_TRUE(SameBits(a.TryGet<LocalTransform>(parts[0][part])->Value,
                                     b.TryGet<LocalTransform>(parts[1][part])->Value));
                EXPECT_EQ(RelocationSerialOf(a, parts[0][part]), RelocationSerialOf(b, parts[1][part]));
            }
            EXPECT_TRUE(SameBits(HistoryOf(leaning).Previous, HistoryOf(upright).Previous));
            EXPECT_TRUE(SameBits(HistoryOf(leaning).Current, HistoryOf(upright).Current));
            EXPECT_EQ(HistoryOf(leaning).State, HistoryOf(upright).State);
        }
    EXPECT_GT(framesLeaning, 20);
}

TEST(BodyRighting, APartWithAHistoryOfItsOwnIsAlsoFirstDrawnAsItWasCarried)
{
    Traveller traveller(FloorToWall(), kAim, 5.0f);
    World& world = traveller.Entities();
    const EntityId pack = HangOn(world, traveller.Pawn, At(Vec3d(0.0f, 0.4f, 0.3f)));
    world.AddComponent(pack, WorldTransformHistory{});
    traveller.Velocity = Vec3d::Zero();
    for (int tick = 0; tick < 2; ++tick)
    {
        PropagateTransforms(world, traveller.Partitions, TransformPropagationDomain::Simulation);
        traveller.Tick();
        world.AdvanceFrame();
    }
    const Transform3f before = PresentationPoseOf(world, pack, 0.5);
    const Transform3f mapping = traveller.Door().AToB;
    traveller.TickThrough(mapping, 0.5f);
    traveller.RightBody(0.5);
    EXPECT_EQ(FollowerCount(traveller), 2u);
    ExpectSameView(PresentationPoseOf(world, pack, 0.5), mapping * before, 1.0e-3f, 1.0e-3f);
}

TEST(BodyRighting, WhatEndsABodysRightingLeavesItUpright)
{
    struct Ending
    {
        const char* Name;
        std::function<void(Traveller&)> End;
    };
    const Ending endings[] = {
        { "a snap", [](Traveller& it) { RequestTransformHistorySnap(it.Entities(), it.Pawn); it.Tick(); } },
        { "a placement", [](Traveller& it) {
             ASSERT_EQ(PlaceEntity(it.Entities(), it.Pawn, Vec3d(1.0f, 2.0f, 3.0f)), PlacementOutcome::Placed);
             it.Tick();
         } },
        { "a discontinuity of the whole frame",
          [](Traveller& it) { CaptureWorldTransformHistory(it.Entities(), it.Partitions, true); } },
        { "a zone that stops running",
          [](Traveller& it) { SettleWorldTransformHistory(it.Entities(), it.Partitions); } },
        { "no time to right in", [](Traveller& it) { it.Righting().Settings.Seconds = 0.0f; } },
        { "a history lost and added again", [](Traveller& it) {
             it.Entities().RemoveComponent<WorldTransformHistory>(it.Pawn);
             it.Entities().AddComponent(it.Pawn, WorldTransformHistory{});
             it.Tick();
         } },
    };
    for (const Ending& ending : endings)
    {
        SCOPED_TRACE(ending.Name);
        LeaningTraveller traveller;
        ending.End(traveller);
        traveller.RightBody(0.5);
        EXPECT_EQ(FollowerCount(traveller), 0u);
        EXPECT_EQ(HistoryOf(traveller).Stance, DrawnStance::Upright);
        EXPECT_TRUE(SameBits(Drawn(traveller, 0.5), Placed(traveller, 0.5)));
    }
}

TEST(BodyRighting, ATeleportAfterTheCrossingInOneFrameStartsNoLean)
{
    Traveller traveller(FloorToWall(), kAim, 5.0f);
    traveller.TickThrough(traveller.Door().AToB, 0.5f);
    RequestTransformHistorySnap(traveller.Entities(), traveller.Pawn);
    traveller.Tick();
    traveller.RightBody(0.5);
    EXPECT_EQ(FollowerCount(traveller), 0u);
    EXPECT_TRUE(SameBits(Drawn(traveller, 0.5), Placed(traveller, 0.5)));
}

TEST(BodyRighting, AnotherEntityInADeadBodysPlaceStandsUpright)
{
    LeaningTraveller traveller;
    World& world = traveller.Entities();
    const EntityId dead = traveller.Pawn;
    world.DestroyEntity(traveller.Camera);
    world.DestroyEntity(dead);
    EntityId born;
    for (int tries = 0; tries < 8 && born.Index != dead.Index; ++tries)
        born = world.CreateEntity();
    ASSERT_EQ(born.Index, dead.Index);
    world.AddComponent(born, WorldTransformHistory{});
    traveller.RightBody(0.6);
    EXPECT_EQ(FollowerCount(traveller), 0u);
    EXPECT_EQ(std::as_const(world).TryGet<WorldTransformHistory>(born)->Stance, DrawnStance::Upright);
}

TEST(BodyRighting, AStructuralChangeCarriesTheLeanAlong)
{
    LeaningTraveller traveller;
    const Transform3f before = Drawn(traveller, 0.5);
    traveller.Entities().AddComponent(traveller.Pawn, PresentationOffset{});
    traveller.RightBody(0.5);
    EXPECT_TRUE(SameBits(Drawn(traveller, 0.5), before));
    EXPECT_EQ(FollowerCount(traveller), 1u);
}

TEST(BodyRighting, NothingIsFollowedWithoutABodyStoodUp)
{
    // An upright link, and a crate, which goes through a tilted one whole and is only moved clear of its plane.
    Traveller walker(WallToWall(), kAim, 0.31f);
    walker.TickUntilCrossed();
    (void)walker.Draw(0.9);
    Traveller crate(FloorToWall(), kAim, 5.0f);
    RigidRelocation whole{ .Mapping = crate.Door().AToB, .TickFraction = 0.5f };
    whole.PoseMapping = whole.Mapping;
    whole.PoseMapping->Position += Vec3d(0.01f, 0.0f, 0.0f);
    ASSERT_EQ(RelocateEntity(crate.Entities(), crate.Pawn, whole).Outcome, RelocationOutcome::Relocated);
    crate.RightBody(0.9);
    for (Traveller* traveller : { &walker, &crate })
        EXPECT_EQ(std::as_const(traveller->Entities()).TryGetResource<PresentationLeans>(), nullptr)
            << "and nothing is kept for it";
}

TEST(BodyRighting, PastTheMostBodiesOneStandsUprightCountedAndLoggedOnceAtEachEnd)
{
    Traveller traveller(FloorToWall(), kAim, 5.0f);
    World& world = traveller.Entities();
    CapturedLog& logged = traveller.Logging.AddSink<CapturedLog>();
    const Transform3f mapping = traveller.Door().AToB;
    const std::vector<EntityId> bodies = AddDrawnBodies(world, PresentationLeans::kMostBodies + 1);
    traveller.Tick();
    const EntityId last = bodies.back();
    for (const EntityId body : bodies)
        RelocateStandingUp(world, body, mapping);
    traveller.Tick();
    traveller.RightBody(0.5);
    ClearFrameRelocations(world);

    const PresentationLeans& followed = std::as_const(world).GetResource<PresentationLeans>();
    EXPECT_EQ(followed.FollowerCount(), PresentationLeans::kMostBodies);
    EXPECT_EQ(followed.Refused(), 1u);
    EXPECT_TRUE(HasLean(world, bodies[PresentationLeans::kMostBodies - 1])) << "the last there is room for";
    EXPECT_FALSE(HasLean(world, last));
    EXPECT_TRUE(SameBits(PresentationPoseOf(world, last, 0.5), PlacedPoseOf(world, last, 0.5)));
    EXPECT_EQ(logged.Warnings().size(), 1u);

    traveller.RightBody(0.6);
    EXPECT_EQ(logged.Warnings().size(), 2u) << "within the limit again";
    traveller.RightBody(0.7);
    EXPECT_EQ(logged.Warnings().size(), 2u);

    world.DestroyEntity(bodies.front());
    RelocateStandingUp(world, last, mapping);
    traveller.Tick();
    traveller.RightBody(0.5);
    EXPECT_TRUE(HasLean(world, last)) << "room again once another is gone";
    EXPECT_TRUE(std::ranges::equal(followed.DrawnLeaning(), std::span(bodies).subspan(1)))
        << "in the order they were followed";
    EXPECT_EQ(followed.Refused(), 1u);
}

TEST(BodyRighting, ABodyAndItsPartsLeanTogetherOrNotAtAll)
{
    for (const std::size_t roomLeft : { 2u, 1u })
    {
        SCOPED_TRACE(roomLeft);
        Traveller traveller(FloorToWall(), kAim, 5.0f);
        World& world = traveller.Entities();
        const Transform3f mapping = traveller.Door().AToB;
        const EntityId pack = HangOn(world, traveller.Pawn, At(Vec3d(0.0f, 0.4f, 0.3f)));
        world.AddComponent(pack, WorldTransformHistory{});
        const std::size_t others = PresentationLeans::kMostBodies - roomLeft;
        const std::vector<EntityId> bodies = AddDrawnBodies(world, others);
        traveller.Tick();
        for (const EntityId body : bodies)
            RelocateStandingUp(world, body, mapping);
        traveller.TickThrough(mapping, 0.5f);
        traveller.RightBody(0.75);

        const bool bothFit = roomLeft == 2;
        EXPECT_EQ(HasLean(world, traveller.Pawn), bothFit);
        EXPECT_EQ(HasLean(world, pack), bothFit);
        const PresentationLeans& followed = std::as_const(world).GetResource<PresentationLeans>();
        EXPECT_EQ(followed.FollowerCount(), bothFit ? PresentationLeans::kMostBodies : others);
        EXPECT_EQ(followed.Refused(), bothFit ? 0u : 2u) << "each that stood at once";
    }
}

TEST(BodyRighting, ALeaningBodyThatCrossesAgainWithAPartThereIsNoRoomForStandsWithIt)
{
    LeaningTraveller traveller;
    World& world = traveller.Entities();
    const Transform3f mapping = Aperture(Vec3d(7.0f, 3.0f, -2.0f), 70.0f, 25.0f, 15.0f);
    const std::vector<EntityId> bodies = AddDrawnBodies(world, PresentationLeans::kMostBodies - 1);
    const EntityId pack = HangOn(world, traveller.Pawn, At(Vec3d(0.0f, 0.4f, 0.3f)));
    world.AddComponent(pack, WorldTransformHistory{});
    traveller.Tick();
    (void)traveller.Draw(0.5);
    for (const EntityId body : bodies)
        RelocateStandingUp(world, body, mapping);
    ASSERT_TRUE(HasLean(world, traveller.Pawn));
    traveller.TickThrough(mapping, 0.0f);
    traveller.RightBody(0.5);

    EXPECT_FALSE(HasLean(world, traveller.Pawn));
    EXPECT_TRUE(SameBits(Drawn(traveller, 0.5), Placed(traveller, 0.5)));
    EXPECT_FALSE(HasLean(world, pack));
    EXPECT_EQ(FollowerCount(traveller), bodies.size());
}
