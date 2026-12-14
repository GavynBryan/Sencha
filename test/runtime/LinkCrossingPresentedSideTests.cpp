// A character walks through a link while frames are drawn at many fractions of
// each tick. No frame may be drawn from behind an aperture's plane inside its
// rectangle: there the aperture is neither seen nor passed through.

#include "WalkedLink.h"

#include <camera/PresentedFrame.h>
#include <render/extract/Camera.h>

#include <gtest/gtest.h>

using namespace walked_link;

namespace
{
constexpr int kFramesPerTick = 16;

struct WalkOutcome
{
    int Frames = 0;
    int FramesBehindAnAperture = 0;
    float DeepestBehind = 0.0f;
    bool Crossed = false;
};

// Metres behind `frame`'s plane the eye stands, inside its rectangle; zero in front or beside it.
float BehindInsideRectangle(const ApertureFrame& frame, const Vec3d& eye)
{
    const float behind = -ApertureSignedDistance(frame, eye);
    if (behind <= 0.0f || behind > 1.0f)
        return 0.0f;
    return InsideApertureRectangle(frame, ApertureCoordinates(frame, eye), 0.0f) ? behind : 0.0f;
}

WalkOutcome WalkThrough(float speed, float startInFront)
{
    WalkedLink walk(startInFront);
    World& world = walk.Zones.Entities();
    WalkOutcome outcome;
    const int ticks = static_cast<int>((startInFront + 0.2f) / (speed * kTickSeconds)) + 2;
    for (int tick = 0; tick < ticks; ++tick)
    {
        walk.Tick(speed);
        for (int frame = 0; frame < kFramesPerTick; ++frame)
        {
            const double alpha = (frame + 0.5) / kFramesPerTick;
            const PresentedFrame presented =
                ResolvePresentedFrame(world, walk.Camera, RenderExtent{ 1280, 720 },
                                      PresentationTime{ .Alpha = alpha, .FrameIndex = 1 });
            CameraRenderData drawn;
            if (!presented.Valid || !CameraRenderDataSystem::Build(presented, world, drawn))
            {
                ADD_FAILURE() << "no presented frame";
                return outcome;
            }
            const float behindEntry = BehindInsideRectangle(walk.Door().FrameA, drawn.Position);
            const float behindExit = BehindInsideRectangle(walk.Door().FrameB, drawn.Position);
            const float behind = std::max(behindEntry, behindExit);
            ++outcome.Frames;
            if (behind > 0.0f)
            {
                ++outcome.FramesBehindAnAperture;
                outcome.DeepestBehind = std::max(outcome.DeepestBehind, behind);
            }
        }
    }
    outcome.Crossed = walk.Serial() == 1;
    return outcome;
}
} // namespace

TEST(LinkCrossingPresentedSide, NoFrameOfAWalkThroughIsDrawnFromBehindAnAperture)
{
    struct Row
    {
        float Speed;
        float StartInFront;
    };
    // Metres a second; the start decides how far past the plane the crossing tick ends.
    const Row rows[] = {
        { 0.3f, 0.1010f }, { 0.6f, 0.1010f }, { 0.6f, 0.1050f }, { 1.0f, 0.1010f }, { 1.0f, 0.1100f },
        { 1.19f, 0.1010f }, { 3.0f, 0.2010f }, { 3.0f, 0.2400f }, { 6.0f, 0.3010f }, { 6.0f, 0.3900f },
    };
    for (const Row& row : rows)
    {
        const WalkOutcome outcome = WalkThrough(row.Speed, row.StartInFront);
        EXPECT_TRUE(outcome.Crossed) << row.Speed;
        EXPECT_EQ(outcome.FramesBehindAnAperture, 0)
            << "speed " << row.Speed << " start " << row.StartInFront << " deepest " << outcome.DeepestBehind;
    }
}
