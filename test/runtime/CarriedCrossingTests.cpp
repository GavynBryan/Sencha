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
#include <vector>

using namespace tilted_link_traveller;

namespace
{
constexpr double kAlphas[] = { 0.0, 0.1, 0.25, 0.4, 0.5, 0.65, 0.8, 0.95 };
constexpr float kStartsInFront = 0.63f;
// A stored frame is put on a world axis from up to 0.26 degrees off it, and nothing more may show.
constexpr float kSnapRadians = 4.6e-3f;
constexpr float kRoundingRadians = 1.0e-3f;
// How far past the exit's plane a centre is put at least, which every link moves it on by.
constexpr float kPutPastThePlane = ApertureTolerance::ExitSeparation + 2.0e-3f;
const Vec2d kStick(0.3, 0.8);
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

// The last leans by a hair that storing a frame takes off.
std::vector<Passage> EveryPassage()
{
    std::vector<Passage> passages = Tilted();
    passages.push_back(WallToWall());
    passages.push_back({ "wall to wall lying on its side", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 0, 90) });
    passages.push_back({ "wall to one an hair off its side", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 0, 89.8f) });
    return passages;
}

GravityFrame FrameDrawnIn(Traveller& traveller, const GravityFrame& before, double alpha)
{
    const bool past = PresentationSampleOf(traveller.Entities(), traveller.Pawn, alpha).Serial != 0;
    return past ? traveller.Frame() : before;
}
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
                    traveller.Tick();
                    for (const double alpha : kAlphas)
                    {
                        SCOPED_TRACE(::testing::Message() << "tick " << tick << ", alpha " << alpha);
                        ASSERT_FALSE(IsDrawnBeforeTiltingCrossing(traveller.Entities(), traveller.Pawn, alpha))
                            << "nothing holds the pitch";
                        const PresentedView view = traveller.Draw(alpha);
                        ASSERT_TRUE(traveller.Lean().IsSettled());
                        ASSERT_FALSE(HasLean(traveller.Entities(), traveller.Pawn));

                        const GravityFrame drawnIn = FrameDrawnIn(traveller, before, alpha);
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
        const GravityFrame before = traveller.Frame();
        const std::uint32_t serialBefore = traveller.Serial();
        if (tick == 5 && then == Then::ToldItWasCarriedOn)
            ReconcileThroughWithAim(traveller, kOntoAWall, kOntoAWall.Rotation, LinkGravity::Carried);
        if (tick == 5 && then == Then::CarriedOn)
            TickCarriedThrough(traveller, kOntoAWall);
        else
            traveller.Tick([](const Vec3d&, const Vec3d&) {});
        for (const double alpha : kAlphas)
        {
            const bool drawnBefore =
                PresentationSampleOf(traveller.Entities(), traveller.Pawn, alpha).Serial == serialBefore;
            seen.push_back(SeenNow(traveller, drawnBefore ? before : traveller.Frame(), alpha));
        }
    }
    return seen;
}
} // namespace

TEST(CarriedCrossing, CarriedOnBeforeTheyAreUprightTheyGoOnComingUprightAsIfNothingHappened)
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
TEST(CarriedCrossing, ToldTheyWereCarriedOnBeforeTheyAreUprightTheirViewGoesOnComingUprightAsBefore)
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
            (void)SeenNow(traveller, frame, 1.0);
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

std::vector<Seen> SeenAfterBeingTold(const std::vector<ToldOf>& crossings, const AimAngles& aim)
{
    Traveller traveller(WallToWall(), aim, 30.0f);
    traveller.Tick();
    (void)traveller.Draw(1.0);
    for (const ToldOf& told : crossings)
        ReconcileThroughWithAim(traveller, told.Mapping, told.Mapping.Rotation, told.Gravity);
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
TEST(CarriedCrossing, ToldOfAnOrdinaryLinkAndOneThatCarriesTheViewRightsAsFromTheFirstAlone)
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
