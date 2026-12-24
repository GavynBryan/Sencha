// A link that carries gravity: whoever goes through keeps every number of theirs in their own axes, on the tick and
// in every frame drawn, whichever way they stood and however the link lies (docs/zone/links.md, "Carrying gravity").

#include "../support/TiltedLinkTraveller.h"
#include "../support/TurnedUps.h"

#include <movement/LinkCrossingLog.h>
#include <movement/MovementIntent.h>
#include <movement/SteerAlong.h>
#include <movement/components/MotionChannels.h>
#include <world/GravityFrameChanges.h>
#include <world/relocation/RelocationRules.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <vector>

using namespace tilted_link_traveller;

namespace
{
constexpr double kAlphas[] = { 0.0, 0.1, 0.25, 0.4, 0.5, 0.65, 0.8, 0.95 };
constexpr float kStartsInFront = 0.63f;
// A stored frame is put on a world axis from up to 0.25 degrees off it, and nothing more may show.
constexpr float kSnapRadians = 4.5e-3f;
constexpr float kRoundingRadians = 1.0e-3f;
// How far past the exit's plane a centre is put at least, which every link moves it on by.
constexpr float kPutPastThePlane = ApertureTolerance::ExitSeparation + 2.0e-3f;
const Vec2d kStick(0.3, 0.8);
// Yaw and pitch: a little up and far up, and down to nearly the ground, none past where a look stops.
constexpr AimAngles kAimsCarried[] = { { 0.1f, 0.05f }, { 2.1f, 0.5f }, { -1.0f, -0.9f }, { 0.8f, -1.3f } };

Passage Carrying(Passage passage)
{
    passage.Gravity = LinkGravity::Carried;
    return passage;
}

std::vector<TurnedUp> FramesStoodIn()
{
    std::vector<TurnedUp> frames = TurnsOntoAnything();
    frames.push_back({ "on the floor", Quatf::Identity() });
    for (TurnedUp& frame : frames)
        frame.Rotation = *CanonicalGravityFrame(frame.Rotation);
    return frames;
}

// The tilted ones, a doorway, a doorway lying on its side, and one that lies so but for a hair that storing a frame
// takes off.
std::vector<Passage> EveryPassage()
{
    std::vector<Passage> passages = Tilted();
    passages.push_back(WallToWall());
    passages.push_back({ "wall to wall lying on its side", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 0, 90) });
    passages.push_back({ "wall to one an hair off its side", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 0, 89.8f) });
    return passages;
}

// A traveller's gravity and serial before a tick, which they are drawn in until the moment in it they crossed.
struct BeforeATick
{
    explicit BeforeATick(Traveller& traveller)
        : Frame(traveller.Frame())
        , Serial(traveller.Serial())
    {
    }

    [[nodiscard]] GravityFrame FrameDrawnIn(Traveller& traveller, double alpha) const
    {
        const bool past = PresentationSampleOf(traveller.Entities(), traveller.Pawn, alpha).Serial != Serial;
        return past ? traveller.Frame() : Frame;
    }

    GravityFrame Frame;
    std::uint32_t Serial;
};

// A view is righted from the last frame drawn before a crossing, so there has to be one.
void DrawAFrameBeforeTheCrossing(Traveller& traveller) { (void)traveller.Draw(1.0); }
} // namespace

TEST(CarriedCrossing, NothingTheTravellerMeasuresInTheirOwnAxesChanges)
{
    for (const Passage& passage : EveryPassage())
        for (const TurnedUp& stands : FramesStoodIn())
            for (const AimAngles& aim : kAimsCarried)
            {
                SCOPED_TRACE(::testing::Message() << passage << ", " << stands.Name << ", yaw " << aim.Yaw);
                Traveller traveller(Carrying(passage), aim, kStartsInFront, stands.Rotation);
                World& world = traveller.Entities();
                const World& reader = world;
                MovementIntent wish;
                SteerAlong(wish, aim, kStick);
                *world.TryGet<MovementIntent>(traveller.Pawn) = wish;
                const GravityFrame before = traveller.Frame();
                const Vec3d velocity = WorldToFrame(before, traveller.Velocity);
                world.TryGet<LocomotionOutput>(traveller.Pawn)->UpAxis = UpOf(before);
                world.TryGet<KinematicState>(traveller.Pawn)->Velocity = traveller.Velocity;
                traveller.TickUntilCrossed();
                ASSERT_FALSE(HasFatalFailure());

                const GravityFrame after = traveller.Frame();
                EXPECT_TRUE(SameFrameBytes(after, CarriedGravityFrame(before, traveller.Door().AToB.Rotation)));
                EXPECT_EQ(traveller.Look().Yaw, aim.Yaw);
                EXPECT_EQ(traveller.Look().Pitch, aim.Pitch);
                EXPECT_EQ(reader.TryGet<MovementIntent>(traveller.Pawn)->WishDir, wish.WishDir);
                const Vec3d carried = WorldToFrame(after, reader.TryGet<KinematicState>(traveller.Pawn)->Velocity);
                EXPECT_LT((carried - velocity).Magnitude(), velocity.Magnitude() * kSnapRadians);
                const Quatf body = reader.TryGet<LocalTransform>(traveller.Pawn)->Value.Rotation;
                EXPECT_LT(AngleBetween(WorldToFrame(after, body), Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw)),
                          kRoundingRadians);
                EXPECT_LT((reader.TryGet<LocomotionOutput>(traveller.Pawn)->UpAxis - UpOf(after)).Magnitude(), 1.0e-5f);
                EXPECT_EQ(reader.TryGet<RelocationSerial>(traveller.Pawn)->LeanTurn, Quatf::Identity());
                if (HasFailure())
                    return;
            }
}

// The view and the body go in at one end and on out of the other in a straight line, turning nothing.
TEST(CarriedCrossing, NoFrameDrawnShowsAStepATurnOrALean)
{
    for (const Passage& passage : EveryPassage())
        for (const TurnedUp& stands : FramesStoodIn())
            for (const AimAngles& aim : kAimsCarried)
            {
                SCOPED_TRACE(::testing::Message() << passage << ", " << stands.Name << ", yaw " << aim.Yaw);
                Traveller traveller(Carrying(passage), aim, kStartsInFront, stands.Rotation);
                const GravityFrame before = traveller.Frame();
                const Quatf lookInFrame = Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f);
                const Vec3d speed = traveller.Velocity;
                const Vec3d eyeAtFirst = std::as_const(traveller.Entities()).TryGet<LocalTransform>(traveller.Pawn)->Value.Position
                    + UpOf(before) * kEyeHeight;
                for (int tick = 0; tick < 40; ++tick)
                {
                    const BeforeATick beforeTick(traveller);
                    traveller.Tick();
                    for (const double alpha : kAlphas)
                    {
                        SCOPED_TRACE(::testing::Message() << "tick " << tick << ", alpha " << alpha);
                        ASSERT_FALSE(IsDrawnBeforeTiltingCrossing(traveller.Entities(), traveller.Pawn, alpha))
                            << "nothing holds the pitch";
                        const PresentedView view = traveller.Draw(alpha);
                        ASSERT_TRUE(traveller.Lean().IsSettled());
                        ASSERT_FALSE(HasLean(traveller.Entities(), traveller.Pawn));

                        const GravityFrame drawnIn = beforeTick.FrameDrawnIn(traveller, alpha);
                        const Transform3f body = PresentationPoseOf(traveller.Entities(), traveller.Pawn, alpha);
                        ASSERT_LT(AngleBetween(body.Rotation, StandingRotation(drawnIn, aim.Yaw)), kRoundingRadians);

                        const Transform3f through = traveller.Door().AToB;
                        const Transform3f seen = traveller.BeyondTheLink(alpha, view);
                        const Vec3d eye = eyeAtFirst + speed * static_cast<float>((tick + alpha) * kDt);
                        ASSERT_LT((seen.Position - through.TransformPoint(eye)).Magnitude(), kPutPastThePlane + kEyeHeight * kSnapRadians);
                        ASSERT_LT(AngleBetween(seen.Rotation, through.Rotation * FrameToWorld(before, lookInFrame)),
                                  kSnapRadians);
                    }
                }
                ASSERT_EQ(traveller.Serial(), 1u);
            }
}

TEST(CarriedCrossing, ThereAndBackIsTheSameGravityToTheByte)
{
    for (const Passage& passage : EveryPassage())
        for (const TurnedUp& stands : TurnsOntoWallsAndCeiling())
        {
            SCOPED_TRACE(::testing::Message() << passage << ", " << stands.Name);
            Traveller traveller(Carrying(passage), {}, kStartsInFront, stands.Rotation);
            const GravityFrame before = traveller.Frame();
            traveller.TickUntilCrossed();
            ASSERT_FALSE(HasFatalFailure());
            EXPECT_TRUE(SameFrameBytes(traveller.Frame(), CarriedGravityFrame(before, traveller.Door().AToB.Rotation)));
            traveller.Velocity = -traveller.Velocity;
            for (int tick = 0; tick < 60 && traveller.Serial() == 1; ++tick)
                traveller.Tick([&](const Vec3d& from, const Vec3d& to) {
                    AdvanceLinkCrossing(traveller.Entities(), nullptr, traveller.Pawn, from, to);
                });
            ASSERT_EQ(traveller.Serial(), 2u);
            EXPECT_TRUE(SameFrameBytes(traveller.Frame(), before));
        }
}

// The console's `query entity.gravity` names it.
TEST(CarriedCrossing, TheLinkIsRememberedAsWhatTurnedIt)
{
    Traveller traveller(Carrying(WallToFloor()), {}, kStartsInFront);
    traveller.TickUntilCrossed();
    const GravityFrameChange* change = LastGravityFrameChange(traveller.Entities(), traveller.Pawn);
    ASSERT_NE(change, nullptr);
    EXPECT_EQ(change->Cause, "link");
    EXPECT_EQ(change->Source, traveller.Door().Link);
    EXPECT_EQ(change->UpBefore, Vec3d::Up());
    EXPECT_EQ(change->Tick, traveller.Ticks - 1) << "the tick it crossed in";
}

TEST(CarriedCrossing, NothingRaisesATravellerOutOfAFloorTheirGravityGoesThrough)
{
    Passage slowly = Carrying(WallToFloor());
    slowly.Speed = 0.5f;
    Traveller traveller(slowly, {}, 0.05f);
    World& world = traveller.Entities();
    world.TryGet<KinematicState>(traveller.Pawn)->Velocity = traveller.Velocity;
    world.TryGet<MotionRequest>(traveller.Pawn)->GravityScale = 1.0f;
    traveller.TickUntilCrossed();
    EXPECT_NEAR(std::as_const(world).TryGet<KinematicState>(traveller.Pawn)->Velocity.Magnitude(), 0.5f, 1.0e-4f);
}

namespace
{
enum class Then
{
    Nothing,
    CarriedOn,
    // By a crossing this machine did not predict: a correction makes it.
    ToldItWasCarriedOn,
};

void TickCarriedThrough(Traveller& traveller, const Transform3f& mapping)
{
    traveller.Tick([&](const Vec3d&, const Vec3d&) {
        ASSERT_EQ(RelocateEntity(traveller.Entities(), traveller.Pawn,
                                 { .Mapping = mapping, .GravityCarriedBy = GravityFrameCause{ .Name = "test" }, .TickFraction = 0.5f })
                      .Outcome,
                  RelocationOutcome::Relocated);
        traveller.Velocity = mapping.Rotation.RotateVector(traveller.Velocity);
    });
}

// What is drawn of a traveller, in their own axes and from the middle of their body.
struct Seen
{
    Quatf View;
    Vec3d Eye;
    Quatf Body;
};

Seen SeenNow(Traveller& traveller, const GravityFrame& drawnIn, double alpha)
{
    const Transform3f view = traveller.Draw(alpha).Pose;
    const Transform3f body = PresentationPoseOf(traveller.Entities(), traveller.Pawn, alpha);
    const Vec3d placed = PlacedPoseOf(traveller.Entities(), traveller.Pawn, alpha).Position;
    return { WorldToFrame(drawnIn, view.Rotation), WorldToFrame(drawnIn, view.Position - placed),
             WorldToFrame(drawnIn, body.Rotation) };
}

void ExpectSeenAlike(const Seen& a, const Seen& b)
{
    EXPECT_LT(AngleBetween(a.View, b.View), 2.0e-3f);
    EXPECT_LT((a.Eye - b.Eye).Magnitude(), 2.0e-3f);
    EXPECT_LT(AngleBetween(a.Body, b.Body), 2.0e-3f);
}

const Transform3f kOntoAWall{ Vec3d(3.0f, 40.0f, 200.0f), Quatf::FromPitchYawRollDegrees({ 0.0f, 90.0f, -90.0f }), Vec3d::One() };

// Tilted by an ordinary link, then a few ticks into coming upright carried through another, or not.
std::vector<Seen> RightedAnd(Then then, const Passage& first, const AimAngles& aim)
{
    Traveller traveller(first, aim, kStartsInFront);
    traveller.TickUntilCrossed();
    std::vector<Seen> seen;
    for (int tick = 0; tick < 24; ++tick)
    {
        const BeforeATick beforeTick(traveller);
        if (tick == 5 && then == Then::ToldItWasCarriedOn)
            ReconcileThroughWithAim(traveller, kOntoAWall, kOntoAWall.Rotation, LinkGravity::Carried);
        if (tick == 5 && then == Then::CarriedOn)
            TickCarriedThrough(traveller, kOntoAWall);
        else
            traveller.Tick([](const Vec3d&, const Vec3d&) {});
        for (const double alpha : kAlphas)
            seen.push_back(SeenNow(traveller, beforeTick.FrameDrawnIn(traveller, alpha), alpha));
    }
    return seen;
}
} // namespace

TEST(CarriedCrossing, CarriedOnWhileRightingTheyGoOnAsIfNothingHappened)
{
    for (const Passage& first : TiltedShortOfAHalfTurn())
        for (const AimAngles& aim : kAimsCarried)
        {
            SCOPED_TRACE(::testing::Message() << first << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            const std::vector<Seen> alone = RightedAnd(Then::Nothing, first, aim);
            const std::vector<Seen> carriedOn = RightedAnd(Then::CarriedOn, first, aim);
            ASSERT_GT(AngleBetween(alone[5 * std::size(kAlphas)].Body, alone.back().Body), 0.1f) << "still leaning";
            for (std::size_t frame = 0; frame < alone.size(); ++frame)
            {
                SCOPED_TRACE(frame);
                ExpectSeenAlike(carriedOn[frame], alone[frame]);
                ASSERT_FALSE(HasFailure());
            }
        }
}

// The body stands at once after a correction, as it does after any; the view goes on.
TEST(CarriedCrossing, ToldTheyWereCarriedOnWhileRightingTheirViewGoesOnAsBefore)
{
    for (const Passage& first : TiltedShortOfAHalfTurn())
        for (const AimAngles& aim : kAimsCarried)
        {
            SCOPED_TRACE(::testing::Message() << first << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            const std::vector<Seen> alone = RightedAnd(Then::Nothing, first, aim);
            const std::vector<Seen> told = RightedAnd(Then::ToldItWasCarriedOn, first, aim);
            for (std::size_t frame = 0; frame < alone.size(); ++frame)
            {
                SCOPED_TRACE(frame);
                ASSERT_LT(AngleBetween(told[frame].View, alone[frame].View), 2.0e-3f);
                ASSERT_LT((told[frame].Eye - alone[frame].Eye).Magnitude(), 2.0e-3f);
            }
        }
}

// The other way about: an ordinary link rights whoever was carried along the up the first one gave them.
TEST(CarriedCrossing, AnOrdinaryLinkJustAfterOneThatCarriedRightsThemAlongTheirNewUp)
{
    const Quatf onTheWall = CarriedGravityFrame({}, kOntoAWall.Rotation).Rotation;
    const Transform3f tilts{ Vec3d(5.0f, 0.0f, 0.0f), Quatf::FromPitchYawRollDegrees({ 70.0f, 30.0f, 0.0f }), Vec3d::One() };
    const Quatf tiltsOnTheWall = onTheWall * tilts.Rotation * onTheWall.Conjugate();
    for (const AimAngles& aim : kAimsCarried)
    {
        SCOPED_TRACE(::testing::Message() << "yaw " << aim.Yaw << ", pitch " << aim.Pitch);
        const auto righted = [&](bool carriedFirst) {
            Traveller traveller(WallToWall(), aim, 30.0f);
            if (carriedFirst)
                TickCarriedThrough(traveller, kOntoAWall);
            else
                traveller.Tick();
            const GravityFrame frame = traveller.Frame();
            DrawAFrameBeforeTheCrossing(traveller);
            traveller.TickThrough({ tilts.Position, carriedFirst ? tiltsOnTheWall : tilts.Rotation, Vec3d::One() }, 0.0f);
            std::vector<Seen> seen;
            for (int tick = 0; tick < 24; ++tick)
            {
                for (const double alpha : kAlphas)
                    seen.push_back(SeenNow(traveller, frame, alpha));
                traveller.Tick([](const Vec3d&, const Vec3d&) {});
            }
            return seen;
        };
        const std::vector<Seen> floor = righted(false);
        const std::vector<Seen> wall = righted(true);
        ASSERT_GT(AngleBetween(floor.front().Body, floor.back().Body), 0.5f);
        for (std::size_t frame = 0; frame < floor.size(); ++frame)
        {
            SCOPED_TRACE(frame);
            ExpectSeenAlike(wall[frame], floor[frame]);
            ASSERT_FALSE(HasFailure());
        }
    }
}

namespace
{
// The view after a correction made `crossings` this machine did not predict, in the traveller's own axes.
struct ToldOf
{
    Transform3f Mapping;
    LinkGravity Gravity = LinkGravity::Preserved;
};

// `drawnWaiting` frames are drawn after the correction and before the tick that draws the body past it.
std::vector<Seen> SeenAfterBeingTold(const std::vector<ToldOf>& crossings, const AimAngles& aim, int drawnWaiting = 0)
{
    Traveller traveller(WallToWall(), aim, 30.0f);
    traveller.Tick();
    DrawAFrameBeforeTheCrossing(traveller);
    for (const ToldOf& told : crossings)
        ReconcileThroughWithAim(traveller, told.Mapping, told.Mapping.Rotation, told.Gravity);
    for (int frame = 0; frame < drawnWaiting; ++frame)
        (void)traveller.Draw(1.0);
    std::vector<Seen> seen;
    for (int tick = 0; tick < 24; ++tick)
    {
        CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);
        for (const double alpha : kAlphas)
            seen.push_back(SeenNow(traveller, traveller.Frame(), alpha));
        traveller.Tick([](const Vec3d&, const Vec3d&) {});
    }
    return seen;
}
} // namespace

TEST(CarriedCrossing, OnlyToldOfItTheViewStillTurnsNothing)
{
    for (const AimAngles& aim : kAimsCarried)
    {
        const std::vector<Seen> seen = SeenAfterBeingTold({ { kOntoAWall, LinkGravity::Carried } }, aim);
        for (const Seen& frame : seen)
        {
            ASSERT_LT(AngleBetween(frame.View, Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f)), kRoundingRadians);
            ASSERT_LT((frame.Eye - Vec3d(0.0f, kEyeHeight, 0.0f)).Magnitude(), 1.0e-3f);
        }
    }
}

// Told of both at once: the second must not hide how the first left them.
TEST(CarriedCrossing, ToldOfATiltAndThenACarryTheViewRightsAsFromTheTilt)
{
    const Transform3f tilts{ Vec3d(5.0f, 0.0f, 0.0f), Quatf::FromPitchYawRollDegrees({ 70.0f, 30.0f, 0.0f }), Vec3d::One() };
    const Transform3f onwards{ Vec3d(0.0f, 0.0f, 3.0f), Quatf::Identity(), Vec3d::One() };
    for (const AimAngles& aim : kAimsCarried)
    {
        SCOPED_TRACE(::testing::Message() << "yaw " << aim.Yaw << ", pitch " << aim.Pitch);
        const std::vector<Seen> onTheFloor = SeenAfterBeingTold({ { tilts }, { onwards } }, aim);
        const std::vector<Seen> carriedOn = SeenAfterBeingTold({ { tilts }, { kOntoAWall, LinkGravity::Carried } }, aim);
        ASSERT_GT(AngleBetween(onTheFloor.front().View, onTheFloor.back().View), 0.3f);
        for (std::size_t frame = 0; frame < onTheFloor.size(); ++frame)
        {
            SCOPED_TRACE(frame);
            ExpectSeenAlike(carriedOn[frame], onTheFloor[frame]);
            ASSERT_FALSE(HasFailure());
        }
    }
}

// Between the correction and the next tick the body is drawn where it was, one serial behind the newest of the two.
TEST(CarriedCrossing, AFrameDrawnBetweenBeingToldAndTheNextTickChangesNothingAfterIt)
{
    const Transform3f tilts{ Vec3d(5.0f, 0.0f, 0.0f), Quatf::FromPitchYawRollDegrees({ 70.0f, 30.0f, 0.0f }), Vec3d::One() };
    const ToldOf carries{ kOntoAWall, LinkGravity::Carried };
    for (const std::vector<ToldOf>& crossings : { std::vector<ToldOf>{ carries, { tilts } }, { { tilts }, carries } })
        for (const AimAngles& aim : kAimsCarried)
            for (const int drawnWaiting : { 1, 3 })
            {
                SCOPED_TRACE(::testing::Message() << "yaw " << aim.Yaw << ", pitch " << aim.Pitch << ", " << drawnWaiting
                                                  << (crossings.front().Gravity == LinkGravity::Carried ? " carried first" : " tilted first"));
                const std::vector<Seen> none = SeenAfterBeingTold(crossings, aim);
                const std::vector<Seen> some = SeenAfterBeingTold(crossings, aim, drawnWaiting);
                ASSERT_GT(AngleBetween(none.front().View, none.back().View), 0.3f);
                for (std::size_t frame = 0; frame < none.size(); ++frame)
                {
                    SCOPED_TRACE(frame);
                    ExpectSeenAlike(some[frame], none[frame]);
                    ASSERT_FALSE(HasFailure());
                }
            }
}

namespace
{
// A frame turned `yaw` about the up of `onto` and leaned `leanDegrees` off it, `towards` being which way round.
Quatf LeaningOff(const Quatf& onto, float yaw, float towards, double leanDegrees)
{
    const Vec3d axis = Quatf::FromAxisAngle(Vec3d::Up(), towards).RotateVector(Vec3d::Right());
    const Quatf lean = Quatf::FromAxisAngle(axis, static_cast<float>(leanDegrees * std::numbers::pi / 180.0));
    return onto * lean * Quatf::FromAxisAngle(Vec3d::Up(), yaw);
}
} // namespace

// A stored frame snaps to a world axis and the body turns with it, by as much as a link may tilt someone and still
// need no righting. The two are measured apart, so at the edge rounding must not come between them.
TEST(CarriedCrossing, NoLinkHungWhereTheSnapStopsLeavesABodyToRight)
{
    Traveller traveller(WallToWall(), {}, 30.0f);
    World& world = traveller.Entities();
    world.AddComponent(traveller.Pawn, RelocationTurns{});
    int snapped = 0;
    int kept = 0;
    int needRighting = 0;
    for (const TurnedUp& stands : FramesStoodIn())
        for (const TurnedUp& onto : FramesStoodIn())
            for (const float yaw : { 0.0f, 0.7f, 2.3f, -1.571f })
                for (const float towards : { 0.0f, 0.4f, 1.571f, 2.9f, 4.4f })
                    for (int step = 0; step <= 60; ++step)
                    {
                        ASSERT_TRUE(SetGravityFrame(world, traveller.Pawn, stands.Rotation, { "test" }));
                        const GravityFrame before = traveller.Frame();
                        const Quatf after = LeaningOff(onto.Rotation, yaw, towards, 0.2400 + step * 0.0005);
                        const Quatf mapping = (after * before.Rotation.Conjugate()).Normalized();
                        ASSERT_EQ(RelocateEntity(world, traveller.Pawn,
                                                 { .Mapping = { Vec3d::Zero(), mapping, Vec3d::One() },
                                                   .GravityCarriedBy = GravityFrameCause{ .Name = "test" } })
                                      .Outcome,
                                  RelocationOutcome::Relocated);
                        const RelocationTurns& turns = *std::as_const(world).TryGet<RelocationTurns>(traveller.Pawn);
                        needRighting += TurnRecordAt(turns, traveller.Serial())->NeedsRighting ? 1 : 0;
                        const bool isSnapped = AngleBetween(traveller.Frame().Rotation, after) > 2.0e-3f;
                        (isSnapped ? snapped : kept) += 1;
                        ClearFrameRelocations(world);
                    }
    EXPECT_EQ(needRighting, 0) << "of " << snapped + kept;
    EXPECT_GT(snapped, 1000) << "the sweep begins where a frame is snapped";
    EXPECT_GT(kept, 1000) << "and ends where it is not";
}

// Whatever order a World's rules were registered in, each member's own axes turn once.
TEST(CarriedCrossing, ALookAndAWishDoNotDependOnWhenTheGravityRuleRuns)
{
    for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
    {
        const auto cross = [&](bool gravityLast) {
            Passage passage = WallToFloor();
            passage.Gravity = gravity;
            Traveller traveller(passage, { 0.4f, -0.3f }, kStartsInFront, TurnsOntoAnything().back().Rotation);
            World& world = traveller.Entities();
            RelocationRules& rules = world.GetResource<RelocationRules>();
            if (gravityLast)
            {
                RelocationRules reordered;
                const ComponentId frame = world.GetComponentId<GravityFrame>();
                for (const bool frames : { false, true })
                    for (const RelocationRules::ComponentRule& rule : rules.ComponentRules())
                        if ((rule.Component == frame) == frames)
                            reordered.Set(rule);
                rules = reordered;
            }
            world.TryGet<MovementIntent>(traveller.Pawn)->WishDir = Vec3d(0.6f, 0.0f, -0.8f);
            traveller.TickUntilCrossed();
            return std::tuple{ traveller.Look().Yaw, traveller.Look().Pitch,
                               std::as_const(world).TryGet<MovementIntent>(traveller.Pawn)->WishDir, traveller.Frame().Rotation };
        };
        EXPECT_EQ(cross(false), cross(true));
    }
}

namespace
{
// Something loose that a link carries: a root without a gravity frame, and a child on it.
struct LooseGroup
{
    LooseGroup()
    {
        World& world = Entities();
        const Transform3f pose{ Vec3d(2.0f, 1.0f, -3.0f), Quatf::FromAxisAngle(Vec3d::Up(), 0.7f), Vec3d::One() };
        Root = world.CreateEntity();
        world.AddComponent(Root, LocalTransform{ pose });
        world.AddComponent(Root, WorldTransform{ pose });
        world.AddComponent(Root, LookOrientation{ .Yaw = kAim.Yaw, .Pitch = kAim.Pitch });
        Child = HangOn(world, Root, { Vec3d(0.0f, 0.5f, 0.0f), Quatf::Identity(), Vec3d::One() });
    }

    World& Entities() { return Zones.Entities(); }
    bool HasFrame(EntityId entity) { return Entities().HasComponent<GravityFrame>(entity); }

    RelocationOutcome CarryThroughATurn(const Quatf& turn)
    {
        return RelocateEntity(Entities(), Root,
                              { .Mapping = { Vec3d(40.0f, 5.0f, 0.0f), turn, Vec3d::One() },
                                .GravityCarriedBy = GravityFrameCause{ .Name = "test" } })
            .Outcome;
    }

    static constexpr AimAngles kAim{ 0.4f, -0.3f };
    LinkedZones Zones;
    EntityId Root;
    EntityId Child;
};
} // namespace

TEST(CarriedCrossing, ATurnThatTiltsGivesALooseRootAFrameAndItsChildNone)
{
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        LooseGroup loose;
        ASSERT_EQ(loose.CarryThroughATurn(turn.Rotation), RelocationOutcome::Relocated);
        ASSERT_TRUE(loose.HasFrame(loose.Root));
        EXPECT_TRUE(SameFrameBytes(GravityFrameOf(loose.Entities(), loose.Root), CarriedGravityFrame({}, turn.Rotation)));
        EXPECT_FALSE(loose.HasFrame(loose.Child));
    }
}

TEST(CarriedCrossing, ATurnAboutTheWorldsUpGivesALooseGroupNoFrame)
{
    const Quatf tiltThatStoringAFrameTakesOff = TurnedByDegrees(0.2f, 0.0f, 0.0f);
    for (const Quatf& turn : { Quatf::Identity(), TurnedByDegrees(0.0f, 33.0f, 0.0f), TurnedByDegrees(0.0f, 180.0f, 0.0f),
                               tiltThatStoringAFrameTakesOff })
    {
        SCOPED_TRACE(turn);
        LooseGroup loose;
        ASSERT_EQ(loose.CarryThroughATurn(turn), RelocationOutcome::Relocated);
        EXPECT_FALSE(loose.HasFrame(loose.Root));
        EXPECT_FALSE(loose.HasFrame(loose.Child));
    }
}

TEST(CarriedCrossing, ALooseGroupThatIsRefusedIsGivenNoFrame)
{
    LooseGroup loose;
    RefuseRelocation<LookOrientation>(loose.Entities());
    ASSERT_EQ(loose.CarryThroughATurn(TurnsOntoWallsAndCeiling().front().Rotation), RelocationOutcome::Refused);
    EXPECT_FALSE(loose.HasFrame(loose.Root));
}

// The turn is a hair off a wall, which storing a frame takes off, so a body turned by the mapping would show.
TEST(CarriedCrossing, AFrameGivenForATurnCountsInThatTurnAsOneItHadAlready)
{
    for (const TurnedUp& wall : TurnsOntoWallsAndCeiling())
    {
        SCOPED_TRACE(wall.Name);
        const Quatf hairOffTheWall = LeaningOff(wall.Rotation, 0.7f, 0.4f, 0.2);
        LooseGroup given;
        LooseGroup had;
        had.Entities().AddComponent(had.Root, GravityFrame{});
        ASSERT_EQ(given.CarryThroughATurn(hairOffTheWall), RelocationOutcome::Relocated);
        ASSERT_EQ(had.CarryThroughATurn(hairOffTheWall), RelocationOutcome::Relocated);

        const World& world = given.Entities();
        const Quatf body = world.TryGet<LocalTransform>(given.Root)->Value.Rotation;
        EXPECT_EQ(body, std::as_const(had.Entities()).TryGet<LocalTransform>(had.Root)->Value.Rotation);
        const Quatf bodyThroughTheMapping = hairOffTheWall * Quatf::FromAxisAngle(Vec3d::Up(), 0.7f);
        EXPECT_GT(AngleBetween(body, bodyThroughTheMapping), 3.0e-3f) << "the hair is taken off the body too";
        EXPECT_EQ(world.TryGet<LookOrientation>(given.Root)->Yaw, LooseGroup::kAim.Yaw);
        EXPECT_EQ(world.TryGet<LookOrientation>(given.Root)->Pitch, LooseGroup::kAim.Pitch);
        EXPECT_EQ(world.GetResource<FrameRelocations>().All().front().AimTurnInFrame, Quatf::Identity());
    }
}
