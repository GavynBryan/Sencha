#include "FpsApproachWalk.h"

#include "../support/AngleBetween.h"

#include <camera/CameraRightingState.h>
#include <camera/PresentedFrame.h>
#include <controller/LookOrientation.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/MovementIntent.h>
#include <world/GravityFrame.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationPose.h>
#include <zone/ResolvedLinks.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>

// docs/zone/links.md, "Carrying gravity": in at an upright doorway and on along a wall, then back to the floor by a
// second link, through the template's real module and input path.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsCarriedDoorway, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    constexpr const char* kWorld = "carried_doorway";
    constexpr float kStanding = 0.92f;
    constexpr float kEastWall = 10.0f;
    const Vec3d kOffTheEastWall(-1.0f, 0.0f, 0.0f);

    // What the player does, each until the next: the first link leads onto the wall and the second back to the floor.
    enum class Act : std::uint8_t
    {
        StandAtFirst,
        WalkIn,
        WalkUpTheWall,
        StandOnTheWall,
        Jump,
        Land,
        WalkBack,
        WalkOut,
        StandAtLast,
        Done,
    };

    constexpr int kStandTicks = 60;
    constexpr int kWalkTicks = 40;
    constexpr int kJumpTicks = 4;
    constexpr int kLandTicks = 90;

    struct Moment
    {
        Act During = Act::StandAtFirst;
        std::uint32_t Serial = 0;
        Vec3d Position;
        Vec3d Velocity;
        Quatf Body;
        GravityFrame Frame;
        SupportKind Support = SupportKind::None;
        AimAngles Look;
        Vec3d Wish;
    };

    std::uint64_t HashOf(const Moment& moment)
    {
        std::uint64_t hash = 14695981039346656037ull;
        const auto add = [&](float value) { hash = (hash ^ std::bit_cast<std::uint32_t>(value)) * 1099511628211ull; };
        for (const Vec3d& value : { moment.Position, moment.Velocity, moment.Wish })
            for (const float component : { value.X, value.Y, value.Z })
                add(component);
        for (const Quatf& value : { moment.Body, moment.Frame.Rotation })
            for (const float component : { value.X, value.Y, value.Z, value.W })
                add(component);
        add(moment.Look.Yaw);
        add(moment.Look.Pitch);
        return (hash ^ static_cast<std::uint64_t>(moment.Support)) * 1099511628211ull;
    }

    // A frame as a window would draw it, in the axes of the player as they are drawn standing.
    struct SeenFrame
    {
        std::uint32_t Serial = 0;
        Quatf View;
        // From where the frame before saw from, that carried through any link gone through between.
        float EyeMoved = 0.0f;
        bool Leaning = false;
    };

    struct CarriedProbe
    {
        Engine* Host = nullptr;
        // Goes round holding forward and nothing else, until this many links are behind it; zero plays the acts.
        std::uint32_t LinksToGoRound = 0;
        std::vector<Moment> Moments;
        std::vector<SeenFrame> Seen;
        Act Now = Act::StandAtFirst;
        int TicksInAct = 0;
        int Frames = 0;
        std::vector<GravityFrame> FrameAtSerial{ GravityFrame{} };
        Transform3f LastView;

        void Play(std::uint32_t serial)
        {
            ++TicksInAct;
            const auto after = [&](int ticks) { return TicksInAct >= ticks; };
            const auto next = [&](bool done) {
                if (!done)
                    return;
                Now = static_cast<Act>(static_cast<int>(Now) + 1);
                TicksInAct = 0;
            };
            switch (Now)
            {
            case Act::StandAtFirst: return next(after(kStandTicks));
            case Act::WalkIn: return next(serial == 1);
            case Act::WalkUpTheWall: return next(after(kWalkTicks));
            case Act::StandOnTheWall: return next(after(kStandTicks));
            case Act::Jump: return next(after(kJumpTicks));
            case Act::Land: return next(after(kLandTicks));
            case Act::WalkBack: return next(serial == 2);
            case Act::WalkOut: return next(after(kWalkTicks));
            case Act::StandAtLast: return next(after(kStandTicks));
            case Act::Done: return;
            }
        }

        [[nodiscard]] bool WalksNow() const
        {
            return LinksToGoRound > 0 || Now == Act::WalkIn || Now == Act::WalkUpTheWall || Now == Act::WalkBack
                || Now == Act::WalkOut;
        }
        [[nodiscard]] bool IsFinished() const
        {
            return LinksToGoRound > 0 ? FrameAtSerial.size() > LinksToGoRound : Now == Act::Done;
        }

        void PostFixed(PostFixedContext& ctx)
        {
            const World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || !world.IsAlive(pawn) || world.TryGet<KinematicState>(pawn) == nullptr)
                return;
            const SupportKind support = world.TryGet<SupportState>(pawn)->Kind;
            // It is handed over some ticks into its fall, sooner or later as the level loads.
            if (Moments.empty() && support != SupportKind::Stable)
                return;
            const std::uint32_t serial = RelocationSerialOf(world, pawn) - FirstSerial(world, pawn);
            const LookOrientation& look = *world.TryGet<LookOrientation>(pawn);
            const Transform3f& body = world.TryGet<LocalTransform>(pawn)->Value;
            Moments.push_back({ .During = Now,
                                .Serial = serial,
                                .Position = body.Position,
                                .Velocity = world.TryGet<KinematicState>(pawn)->Velocity,
                                .Body = body.Rotation,
                                .Frame = GravityFrameOf(world, pawn),
                                .Support = support,
                                .Look = { look.Yaw, look.Pitch },
                                .Wish = world.TryGet<MovementIntent>(pawn)->WishDir });
            if (serial == FrameAtSerial.size())
                FrameAtSerial.push_back(GravityFrameOf(world, pawn));
            Play(serial);
        }

        std::uint32_t FirstSerial(const World& world, EntityId pawn)
        {
            if (Moments.empty())
                SerialAtFirst = RelocationSerialOf(world, pawn);
            return SerialAtFirst;
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            Press(ctx.Input, Hands{ .Forward = WalksNow() && !Moments.empty(), .Jump = Now == Act::Jump && LinksToGoRound == 0 });
            if (IsFinished() || ++Frames > 20000)
                Host->RequestExit();
        }

        void EndFrame(EndFrameContext& ctx)
        {
            if (Moments.empty() || IsFinished())
                return;
            const World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            const PresentedFrame& frame = PublishPresentedFrame(ctx.Entities, ctx.Runtime.GetSimulationClock(),
                                                                ctx.Presentation, RenderExtent{ 1280, 720 }, ctx.Partitions);
            if (!frame.Valid)
                return;
            const std::uint32_t serial =
                PresentationSampleOf(world, pawn, ctx.Presentation.Alpha).Serial - SerialAtFirst;
            const bool wentThrough = !Seen.empty() && serial != Seen.back().Serial;
            const Vec3d from = wentThrough ? ThroughTheLinkInto(world, serial).TransformPoint(LastView.Position)
                                           : LastView.Position;
            Seen.push_back({ .Serial = serial,
                             .View = WorldToFrame(FrameAtSerial.at(serial), frame.Placed.Rotation),
                             .EyeMoved = Seen.empty() ? 0.0f : (frame.Placed.Position - from).Magnitude(),
                             .Leaning = !world.GetResource<CameraRightingState>().LeanFor(frame.Camera).IsSettled() });
            LastView = frame.Placed;
        }

        // The mapping of the link that ended in `serial`: the one onto the wall for an odd one.
        static Transform3f ThroughTheLinkInto(const World& world, std::uint32_t serial)
        {
            for (const ResolvedLink& link : ActiveLinksOf(world))
                if ((std::abs(link.FrameA.Normal.Y) < 0.5f) == (serial % 2 == 1))
                    return link.AToB;
            ADD_FAILURE() << "no link leads there";
            return Transform3f::Identity();
        }

        std::uint32_t SerialAtFirst = 0;
    };

    CarriedProbe WalkedWith(int workers, std::uint32_t linksToGoRound = 0)
    {
        CarriedProbe seen;
        RunFpsLevel<CarriedProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = kWorld }, kFramesPerSecond,
            [&](CarriedProbe& probe) { probe.LinksToGoRound = linksToGoRound; },
            [&](const CarriedProbe& probe) { seen = probe; }, workers);
        return seen;
    }

    std::vector<Moment> During(const std::vector<Moment>& moments, Act act)
    {
        std::vector<Moment> found;
        std::ranges::copy_if(moments, std::back_inserter(found), [&](const Moment& moment) { return moment.During == act; });
        return found;
    }

    float HeightOffTheWall(const Moment& moment) { return kEastWall - moment.Position.X; }
}

TEST(FpsCarriedDoorway, ItWalksInAtTheDoorwayStandsWalksAndJumpsOnTheWallAndWalksBackToTheFloor)
{
    const std::vector<Moment> moments = WalkedWith(0).Moments;
    ASSERT_FALSE(moments.empty());
    ASSERT_EQ(moments.back().Serial, 2u);

    const std::vector<Moment> up = During(moments, Act::WalkUpTheWall);
    EXPECT_NEAR(HeightOffTheWall(up.back()), kStanding, 0.03f) << "on the wall";
    EXPECT_EQ(up.back().Support, SupportKind::Stable);
    EXPECT_GT(up.back().Position.Y - up.front().Position.Y, 2.0f) << "up it, which is onwards";
    EXPECT_NEAR(up.back().Position.Z, up.front().Position.Z, 0.05f);
    for (const Moment& moment : moments)
    {
        ASSERT_EQ(UpOf(moment.Frame), moment.Serial == 1 ? kOffTheEastWall : Vec3d::Up());
    }

    const std::vector<Moment> stood = During(moments, Act::StandOnTheWall);
    EXPECT_LT((stood.back().Position - stood[stood.size() - 20].Position).Magnitude(), 1.0e-3f) << "it stays where it stops";

    const std::vector<Moment> landing = During(moments, Act::Land);
    const auto highest = std::ranges::max_element(landing, {}, HeightOffTheWall);
    EXPECT_GT(HeightOffTheWall(*highest), kStanding + 0.4f) << "it jumps off the wall";
    EXPECT_EQ(landing.back().Support, SupportKind::Stable);
    EXPECT_NEAR(HeightOffTheWall(landing.back()), kStanding, 0.03f) << "and lands on it";

    const Moment& last = moments.back();
    EXPECT_TRUE(SameFrameBytes(last.Frame, moments.front().Frame)) << "the World's again, to the byte";
    EXPECT_EQ(last.Support, SupportKind::Stable);
    EXPECT_NEAR(last.Position.Y, moments.front().Position.Y, 0.01f) << "on the floor";
}

TEST(FpsCarriedDoorway, NothingThePlayerSeesOrHoldsTurnsLeansOrJumps)
{
    const CarriedProbe run = WalkedWith(0);
    const Moment& first = run.Moments.front();
    for (const Moment& moment : run.Moments)
    {
        ASSERT_EQ(moment.Look.Yaw, first.Look.Yaw);
        ASSERT_EQ(moment.Look.Pitch, first.Look.Pitch);
        ASSERT_LT(AngleBetween(WorldToFrame(moment.Frame, moment.Body), first.Body), 1.0e-3f);
    }
    ASSERT_GT(run.Seen.size(), 1000u);
    ASSERT_EQ(run.Seen.back().Serial, 2u);
    // A walk's metres in a frame, and what putting a centre past the exit's plane adds in one tick.
    constexpr float kFastest = 9.0f / static_cast<float>(kFramesPerSecond) + ApertureTolerance::ExitSeparation;
    for (const SeenFrame& frame : run.Seen)
    {
        ASSERT_LT(AngleBetween(frame.View, run.Seen.front().View), 1.0e-3f) << "after " << frame.Serial << " links";
        ASSERT_FALSE(frame.Leaning);
        ASSERT_LT(frame.EyeMoved, kFastest) << "after " << frame.Serial << " links";
    }
}

TEST(FpsCarriedDoorway, EveryTickIsTheSameWhateverTheWorkerCount)
{
    const std::vector<Moment> serial = WalkedWith(0).Moments;
    const std::vector<Moment> parallel = WalkedWith(3).Moments;
    ASSERT_GT(serial.size(), 400u);
    ASSERT_EQ(serial.size(), parallel.size());
    for (std::size_t tick = 0; tick < serial.size(); ++tick)
        ASSERT_EQ(HashOf(serial[tick]), HashOf(parallel[tick])) << "tick " << tick;
}

// One key, held: in at the doorway, up the wall, in at the ceiling, out over the floor and in again.
TEST(FpsCarriedDoorway, HoldingForwardItGoesRoundAndEveryRoundItsGravityIsTheSame)
{
    const std::vector<GravityFrame> frames = WalkedWith(0, 4).FrameAtSerial;
    ASSERT_EQ(frames.size(), 5u);
    for (std::size_t links = 2; links < frames.size(); ++links)
        EXPECT_TRUE(SameFrameBytes(frames[links], frames[links - 2])) << "after " << links << " links";
    EXPECT_TRUE(TurnsNothing(frames.back()));
}
#endif
