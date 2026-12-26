#include "FpsApproachWalk.h"

#include <camera/CameraRightingState.h>
#include <camera/PresentedFrame.h>
#include <controller/Aim.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/transform/PresentationPose.h>
#include <zone/ResolvedLinks.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

// docs/gameplay/camera.md, "Righting", as the fps template's own camera draws the
// momentum world's drop.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsViewRighting, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    constexpr float kNearThePlane = 3.0f;
    constexpr float kEyeReach = 0.71f;
    // Frames nearer together than this are measured as one: rounding would pass for speed.
    constexpr double kShortestFrame = 0.001;

    struct DropView
    {
        int Frames = 0;
        // Drawn from the low room though the body is past the link.
        int FramesBackThrough = 0;
        int FramesLeaning = 0;
        int FramesBehindAPlane = 0;
        // Metres and radians a second, from one frame to the next.
        double FastestMoved = 0.0;
        double FastestTurned = 0.0;
        // How far outside the opening the eye passed the exit's plane; negative inside.
        std::optional<float> OutsideAtThePlane;
        // Every tick's, from the one after the pawn was placed.
        std::vector<Aim> Aims;
        bool EndsLevel = false;
    };

    // Draws every frame of a walk as a window would, and measures the eye about the drop.
    struct EyeProbe : ApproachProbe
    {
        float RightingSeconds = 0.3f;
        DropView Seen;

        void PostFixed(PostFixedContext& ctx)
        {
            if (At != Stage::Booting && At != Stage::Placing && At != Stage::Finished)
                Seen.Aims.push_back(AimOf(ctx.Entities, Pawn));
        }

        void EndFrame(EndFrameContext& ctx)
        {
            World& world = ctx.Entities;
            CameraRightingState* righting = world.TryGetResource<CameraRightingState>();
            if (righting == nullptr || !Pawn.IsValid())
                return;
            righting->Settings.Seconds = RightingSeconds;
            const PresentedFrame& frame = PublishPresentedFrame(world, ctx.Runtime.GetSimulationClock(),
                                                                ctx.Presentation, RenderExtent{ 1280, 720 },
                                                                ctx.Partitions);
            if (!frame.Valid || (At != Stage::Walking && At != Stage::Leaving && At != Stage::Returning))
                return;
            Seen.EndsLevel = righting->LeanFor(frame.Camera).IsSettled()
                && std::abs(frame.View.Pose.Rotation.RotateVector(Vec3d::Right()).Y) < 0.05f;
            for (const ResolvedLink& link : ActiveLinksOf(world))
                if (link.FrameA.Origin.Magnitude() < 0.1f)
                    Measure(world, PresentationClock::At(ctx.Runtime.GetSimulationClock(), ctx.Presentation.Alpha),
                            link, frame.View, !righting->LeanFor(frame.Camera).IsSettled());
        }

        void Measure(const World& world, const PresentationClock& now, const ResolvedLink& drop,
                     const PresentedView& view, bool leaning)
        {
            const bool bodyIsPast = PresentationPoseOf(world, Pawn, now.Alpha).Position.X > 50.0f;
            const bool drawnPast = bodyIsPast != view.CarriedThrough.IsValid();
            const Transform3f pose = drawnPast ? view.Pose : drop.AToB * view.Pose;
            const float ahead = ApertureSignedDistance(drop.FrameB, pose.Position);
            if (std::abs(ahead) > kNearThePlane)
                return;
            ++Seen.Frames;
            Seen.FramesBackThrough += bodyIsPast && !drawnPast ? 1 : 0;
            Seen.FramesLeaning += leaning ? 1 : 0;
            const ApertureFrame& side = drawnPast ? drop.FrameB : drop.FrameA;
            const Vec2d at = ApertureCoordinates(side, view.Pose.Position);
            if (ApertureSignedDistance(side, view.Pose.Position) < -1.0e-3f
                && InsideApertureRectangle(side, at, kEyeReach))
                ++Seen.FramesBehindAPlane;
            const double elapsed = now.Seconds() - LastSeconds;
            if (Last && elapsed > kShortestFrame)
            {
                const Quatf turn = Last->Rotation.Conjugate() * pose.Rotation;
                const float turned = 2.0f * std::atan2(Vec3d(turn.X, turn.Y, turn.Z).Magnitude(), std::abs(turn.W));
                Seen.FastestMoved =
                    std::max(Seen.FastestMoved, (pose.Position - Last->Position).Magnitude() / elapsed);
                Seen.FastestTurned = std::max(Seen.FastestTurned, turned / elapsed);
                if (ApertureSignedDistance(drop.FrameB, Last->Position) < 0.0f && ahead >= 0.0f)
                {
                    const Vec2d through = ApertureCoordinates(drop.FrameB, pose.Position);
                    Seen.OutsideAtThePlane = std::max(std::abs(through.X) - drop.FrameB.HalfExtents.X,
                                                      std::abs(through.Y) - drop.FrameB.HalfExtents.Y);
                }
            }
            if (!Last || elapsed > kShortestFrame)
            {
                Last = pose;
                LastSeconds = now.Seconds();
            }
        }

        std::optional<Transform3f> Last;
        double LastSeconds = 0.0;
    };

    DropView SeeTheDrop(const Approach& approach, float rightingSeconds)
    {
        DropView seen;
        RunFpsLevel<EyeProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = "momentum" }, kFramesPerSecond,
            [&](EyeProbe& probe) {
                probe.Approaches = { approach };
                probe.RightingSeconds = rightingSeconds;
            },
            [&](const EyeProbe& probe) {
                seen = probe.Seen;
                ASSERT_EQ(probe.Outcomes.size(), 1u);
                EXPECT_EQ(probe.Outcomes[0].Crossings, 1u);
            });
        return seen;
    }

    Approach Drop(std::string name, const Vec3d& start, const Hands& input)
    {
        return Approach{ .Name = std::move(name), .Start = start, .Input = input, .LeaveTicks = 0, .Return = Hands{} };
    }
}

TEST(FpsViewRighting, TheDropIsOneMotionThroughTheOpening)
{
    for (const Approach& approach : { Drop("no key held", { 0.0f, 14.9f, 0.0f }, {}),
                                      Drop("walked in", { 0.0f, 14.95f, 3.0f }, { .Forward = true }),
                                      Drop("from the west side", { -3.0f, 14.95f, 0.0f }, { .Right = true }) })
    {
        SCOPED_TRACE(approach.Name);
        const DropView seen = SeeTheDrop(approach, 0.3f);
        EXPECT_GT(seen.Frames, 40);
        EXPECT_GT(seen.FramesLeaning, 20);
        EXPECT_GT(seen.FramesBackThrough, 3) << "the eye comes out after its body, drawn from the low room till then";
        EXPECT_EQ(seen.FramesBehindAPlane, 0);
        // The fall's 25 metres a second and 3.5 along it from the righting; a quarter turn at most 1.5 times
        // as fast as over the whole 0.3 s.
        EXPECT_LT(seen.FastestMoved, 29.0);
        EXPECT_LT(seen.FastestTurned, 1.05 * 1.5 * std::numbers::pi / 2.0 / 0.3);
        ASSERT_TRUE(seen.OutsideAtThePlane.has_value());
        EXPECT_LT(*seen.OutsideAtThePlane, 0.0f);
        EXPECT_TRUE(seen.EndsLevel);
    }
}

TEST(FpsViewRighting, TheAimIsTheSameWithItAndWithoutIt)
{
    // With no key held every tick after the pawn is placed is the same in both runs.
    const Approach drop = Drop("no key held", { 0.0f, 14.9f, 0.0f }, {});
    const DropView with = SeeTheDrop(drop, 0.3f);
    const DropView without = SeeTheDrop(drop, 0.0f);
    EXPECT_GT(with.FramesLeaning, 20);
    EXPECT_EQ(without.FramesLeaning, 0);
    // Each run ends on a frame, so one may last a tick longer.
    const std::size_t ticks = std::min(with.Aims.size(), without.Aims.size());
    ASSERT_GT(ticks, 120u);
    EXPECT_GT(with.Aims[ticks - 1].Origin.X, 50.0f) << "past the link";
    for (std::size_t tick = 0; tick < ticks; ++tick)
    {
        ASSERT_EQ(with.Aims[tick].Origin, without.Aims[tick].Origin) << tick;
        ASSERT_EQ(with.Aims[tick].Direction, without.Aims[tick].Direction) << tick;
    }
}
#endif
