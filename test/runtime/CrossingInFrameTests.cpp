// A link crossed by someone standing on a wall: whether it keeps THEM standing is what turns their view, body, aim and
// wish, so all of it is what someone on the floor of the turned scene gets, in the traveller's own axes. An ordinary
// doorway is one of them (docs/gameplay/relocation.md, "Upright travellers").

#include "../support/TiltedLinkTraveller.h"
#include "../support/TurnedUps.h"

#include <movement/MovementIntent.h>
#include <movement/SteerAlong.h>
#include <movement/components/MotionChannels.h>
#include <world/relocation/RelocationTurns.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace tilted_link_traveller;

namespace
{
constexpr double kAlphas[] = { 0.1, 0.35, 0.6, 0.85 };
constexpr float kMetres = 2.0e-3f;
constexpr float kRadians = 2.0e-3f;
constexpr int kTicksSeen = 45;
// Reaches the plane part of the way through a tick at every passage's speed, so rounding never picks the tick.
constexpr float kStartsInFront = 0.63f;
const Vec2d kStick(0.3, 0.8);
// None is carried exactly half a turn over, where rounding picks which way a view turns back.
constexpr AimAngles kAimsCarried[] = { { 0.1f, 0.05f }, { 2.1f, 0.5f }, { -1.0f, -0.9f }, { 0.8f, -1.3f } };

std::vector<TurnedUp> StoredFrames()
{
    std::vector<TurnedUp> frames = TurnsOntoAnything();
    for (TurnedUp& frame : frames)
        frame.Rotation = *CanonicalGravityFrame(frame.Rotation);
    return frames;
}

// A frame as it was drawn, turned back into the axes of the one who crosses.
struct SeenFrame
{
    Transform3f View;
    Transform3f Body;
    bool ViewIsLeaning = false;
    bool ViewIsThroughTheLink = false;
};

struct SeenTick
{
    std::uint32_t Serial = 0;
    AimAngles Look;
    Vec3d Wish;
    Vec3d Velocity;
    Quatf Body;
    Vec3d UpOfTheTick;
    std::vector<SeenFrame> Frames{};
};

Transform3f InFrame(const GravityFrame& frame, const Transform3f& pose)
{
    return { WorldToFrame(frame, pose.Position), WorldToFrame(frame, pose.Rotation), Vec3d::One() };
}

// `passage` is as the traveller's own axes have it; the level is that turned by `stands`.
std::vector<SeenTick> Cross(const Passage& passage, const AimAngles& aim, const Quatf& stands)
{
    Traveller traveller(Turned(passage, stands), aim, kStartsInFront, stands);
    World& world = traveller.Entities();
    const World& reader = world;
    const GravityFrame frame = traveller.Frame();
    MovementIntent wish;
    SteerAlong(wish, aim, kStick);
    *world.TryGet<MovementIntent>(traveller.Pawn) = wish;
    world.TryGet<LocomotionOutput>(traveller.Pawn)->UpAxis = UpOf(frame);
    std::vector<SeenTick> seen;
    for (int tick = 0; tick < kTicksSeen; ++tick)
    {
        traveller.Tick();
        SeenTick now{ .Serial = traveller.Serial(),
                      .Look = { traveller.Look().Yaw, traveller.Look().Pitch },
                      .Wish = reader.TryGet<MovementIntent>(traveller.Pawn)->WishDir,
                      .Velocity = WorldToFrame(frame, traveller.Velocity),
                      .Body = WorldToFrame(frame, reader.TryGet<LocalTransform>(traveller.Pawn)->Value.Rotation),
                      .UpOfTheTick = WorldToFrame(frame, reader.TryGet<LocomotionOutput>(traveller.Pawn)->UpAxis) };
        for (const double alpha : kAlphas)
        {
            const PresentedView view = traveller.Draw(alpha);
            now.Frames.push_back({ .View = InFrame(frame, view.Pose),
                                   .Body = InFrame(frame, PresentationPoseOf(world, traveller.Pawn, alpha)),
                                   .ViewIsLeaning = !traveller.Lean().IsSettled(),
                                   .ViewIsThroughTheLink = view.CarriedThrough.IsValid() });
        }
        seen.push_back(std::move(now));
    }
    return seen;
}

void ExpectSeenAlike(const std::vector<SeenTick>& turned, const std::vector<SeenTick>& floor)
{
    ASSERT_EQ(floor.back().Serial, 1u);
    for (std::size_t tick = 0; tick < floor.size(); ++tick)
    {
        SCOPED_TRACE(::testing::Message() << "tick " << tick);
        const SeenTick& a = turned[tick];
        const SeenTick& b = floor[tick];
        ASSERT_EQ(a.Serial, b.Serial);
        ASSERT_NEAR(YawBetween(a.Look.Yaw, b.Look.Yaw), 0.0f, kRadians);
        ASSERT_NEAR(a.Look.Pitch, b.Look.Pitch, kRadians);
        ASSERT_LT((a.Wish - b.Wish).Magnitude(), kRadians);
        ASSERT_LT((a.Velocity - b.Velocity).Magnitude(), kMetres * 10.0f);
        ASSERT_LT(AngleBetween(a.Body, b.Body), kRadians);
        ASSERT_LT((a.UpOfTheTick - Vec3d::Up()).Magnitude(), 1.0e-5f) << "it stands as it stood";
        for (std::size_t frame = 0; frame < b.Frames.size(); ++frame)
        {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            ASSERT_EQ(a.Frames[frame].ViewIsLeaning, b.Frames[frame].ViewIsLeaning);
            ASSERT_EQ(a.Frames[frame].ViewIsThroughTheLink, b.Frames[frame].ViewIsThroughTheLink);
            ASSERT_NO_FATAL_FAILURE(ExpectSameView(a.Frames[frame].View, b.Frames[frame].View, kMetres, kRadians));
            ASSERT_NO_FATAL_FAILURE(ExpectSameView(a.Frames[frame].Body, b.Frames[frame].Body, kMetres, kRadians));
            if (::testing::Test::HasFailure())
                return;
        }
    }
}

// Doorways and an opening in a floor over one in a ceiling: links that turn the World about its own up alone.
std::vector<Passage> KeepingTheWorldsUp()
{
    return { { "doorway to doorway", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 90) },
             { "doorway round a bend", Aperture(kEntryAt, 0, 200), Aperture(kExitAt, 0, 55) },
             { "floor to ceiling", Aperture(kEntryAt, 90, 0), Aperture(kExitAt, -90, 40), 9.0f } };
}
} // namespace

TEST(CrossingInFrame, ATiltedLinkDoesToSomeoneOnAWallWhatItDoesToSomeoneOnTheFloor)
{
    std::vector<Passage> passages = TiltedShortOfAHalfTurn();
    passages.push_back(WallToWall());
    for (const Passage& passage : passages)
        for (const AimAngles& aim : kAimsCarried)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            const std::vector<SeenTick> floor = Cross(passage, aim, Quatf::Identity());
            for (const TurnedUp& frame : StoredFrames())
            {
                SCOPED_TRACE(frame.Name);
                ASSERT_NO_FATAL_FAILURE(ExpectSeenAlike(Cross(passage, aim, frame.Rotation), floor));
            }
        }
}

// The World sees no tilt in these. Someone on a wall is tilted by one, and is stood up again along their own up.
TEST(CrossingInFrame, AnOrdinaryDoorwayRightsSomeoneOnAWallAboutTheirOwnUp)
{
    int tiltedForThem = 0;
    for (const Passage& passage : KeepingTheWorldsUp())
        for (const TurnedUp& frame : StoredFrames())
        {
            const Passage asTheyHaveIt = Turned(passage, frame.Rotation.Conjugate());
            for (const AimAngles& aim : kAimsCarried)
            {
                SCOPED_TRACE(::testing::Message() << passage << ", " << frame.Name << ", yaw " << aim.Yaw << ", pitch "
                                                  << aim.Pitch);
                const std::vector<SeenTick> crossed = Cross(asTheyHaveIt, aim, frame.Rotation);
                ASSERT_NO_FATAL_FAILURE(ExpectSeenAlike(crossed, Cross(asTheyHaveIt, aim, Quatf::Identity())));
                tiltedForThem += std::ranges::any_of(crossed, [](const SeenTick& tick) {
                    return std::ranges::any_of(tick.Frames, &SeenFrame::ViewIsLeaning);
                });
            }
        }
    EXPECT_GT(tiltedForThem, 50) << "most of them tilt most of those who stand on a wall";
}

TEST(CrossingInFrame, TheTurnKeptForCommandsIsInTheFrameTheLookIsMeasuredIn)
{
    for (const TurnedUp& frame : StoredFrames())
    {
        SCOPED_TRACE(frame.Name);
        Traveller traveller(Turned(WallToFloor(), frame.Rotation), { 0.3f, -0.4f }, 0.31f, frame.Rotation);
        World& world = traveller.Entities();
        world.AddComponent(traveller.Pawn, RelocationTurns{});
        const AimAngles before{ traveller.Look().Yaw, traveller.Look().Pitch };
        traveller.TickUntilCrossed();
        const RelocationTurns turns = *std::as_const(world).TryGet<RelocationTurns>(traveller.Pawn);
        ASSERT_EQ(turns.Count, 1u);
        const AimAngles carried = TurnAim(before, turns.AimTurnsInFrame.Values[0]).Aim;
        EXPECT_NEAR(YawBetween(carried.Yaw, traveller.Look().Yaw), 0.0f, 1.0e-5f);
        EXPECT_NEAR(carried.Pitch, traveller.Look().Pitch, 1.0e-5f);
        EXPECT_LT(AngleBetween(turns.Rotations.Values[0], traveller.Door().AToB.Rotation), 1.0e-6f)
            << "the link's own turn is the World's";
    }
}

namespace
{
// The view after a correction that made a crossing this machine did not predict, `passage`'s link, and with
// `thenAnother` a second that turns the traveller about their own up.
std::vector<Transform3f> ViewsAfterCrossingsToldOf(const Passage& passage, const AimAngles& aim, const Quatf& stands,
                                                   bool thenAnother)
{
    Traveller traveller(Turned(passage, stands), aim, 5.0f, stands);
    const GravityFrame frame = traveller.Frame();
    traveller.Tick();
    (void)traveller.Draw(1.0);
    const ResolvedLink door = traveller.Door();
    ReconcileThroughWithAim(traveller, door.AToB,
                            AimRotationThrough(door.AToB.Rotation, door.FrameA.Normal, UpOf(frame)));
    const Quatf aboutTheirUp = stands * Quatf::FromAxisAngle(Vec3d::Up(), 0.7f) * stands.Conjugate();
    if (thenAnother)
        ReconcileThroughWithAim(traveller, Transform3f{ Vec3d(3.0f, 0.0f, 0.0f), aboutTheirUp, Vec3d::One() }, aboutTheirUp);
    std::vector<Transform3f> views;
    for (int tick = 0; tick < 24; ++tick)
    {
        CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);
        for (const double alpha : kAlphas)
        {
            const Transform3f placed = PlacedPoseOf(traveller.Entities(), traveller.Pawn, alpha);
            Transform3f view = traveller.Draw(alpha).Pose;
            view.Position = view.Position - placed.Position;
            views.push_back(InFrame(frame, view));
        }
        traveller.Tick();
    }
    return views;
}
}

TEST(CrossingInFrame, ACrossingOnlyToldOfRightsTheViewAboutTheTravellersOwnUp)
{
    for (const TurnedUp& frame : StoredFrames())
    {
        const Passage doorway = Turned(WallToWall(), frame.Rotation.Conjugate());
        for (const Passage& passage : { WallToFloor(), FloorToWall(), doorway })
            for (const bool thenAnother : { false, true })
            {
                SCOPED_TRACE(::testing::Message() << frame.Name << ", " << passage << ", then another " << thenAnother);
                const AimAngles aim{ 0.4f, -0.3f };
                const std::vector<Transform3f> floor =
                    ViewsAfterCrossingsToldOf(passage, aim, Quatf::Identity(), thenAnother);
                const std::vector<Transform3f> wall =
                    ViewsAfterCrossingsToldOf(passage, aim, frame.Rotation, thenAnother);
                for (std::size_t view = 0; view < floor.size(); ++view)
                {
                    SCOPED_TRACE(view);
                    ExpectSameView(wall[view], floor[view], kMetres, kRadians);
                    ASSERT_FALSE(HasFailure());
                }
            }
    }
}
