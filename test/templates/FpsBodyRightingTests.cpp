#include "FpsApproachWalk.h"

#include <camera/CameraRightingState.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationLeans.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <vector>

// docs/gameplay/relocation.md, "Righting a body", as the engine's own frame runs it over the momentum
// world's drop.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsBodyRighting, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    struct PawnTick
    {
        Transform3f Local;
        Transform3f World;
        Vec3d Velocity;
        std::uint32_t Serial = 0;
    };

    bool SameBits(const PawnTick& a, const PawnTick& b)
    {
        return std::memcmp(&a.Local, &b.Local, sizeof(a.Local)) == 0
            && std::memcmp(&a.World, &b.World, sizeof(a.World)) == 0
            && std::memcmp(&a.Velocity, &b.Velocity, sizeof(a.Velocity)) == 0 && a.Serial == b.Serial;
    }

    struct Fall
    {
        // Every tick's, from the one after the pawn was placed.
        std::vector<PawnTick> Ticks;
        int FramesLeaning = 0;
        bool EndsUpright = false;
    };

    // Draws every frame's transforms as a window's extraction does.
    struct BodyProbe : ApproachProbe
    {
        float RightingSeconds = 0.3f;
        Fall Seen;

        void PostFixed(PostFixedContext& ctx)
        {
            if (At == Stage::Booting || At == Stage::Placing || At == Stage::Finished)
                return;
            const World& world = ctx.Entities;
            Seen.Ticks.push_back({ .Local = world.TryGet<LocalTransform>(Pawn)->Value,
                                   .World = world.TryGet<WorldTransform>(Pawn)->Value,
                                   .Velocity = world.TryGet<KinematicState>(Pawn)->Velocity,
                                   .Serial = RelocationSerialOf(world, Pawn) });
        }

        void EndFrame(EndFrameContext& ctx)
        {
            World& world = ctx.Entities;
            world.GetResource<CameraRightingState>().Settings.Seconds = RightingSeconds;
            if (!Pawn.IsValid())
                return;
            PropagateTransforms(world, ctx.Partitions, TransformPropagationDomain::Presentation, false,
                                ctx.Presentation.Alpha);
            TakeLeansOffDescendants(world, ctx.Partitions, ctx.Presentation.Alpha);
            const bool upright = PresentationPoseOf(world, Pawn, ctx.Presentation.Alpha)
                == SettledPresentationSampleOf(world, Pawn, ctx.Presentation.Alpha).Pose;
            Seen.FramesLeaning += upright ? 0 : 1;
            Seen.EndsUpright = upright;
        }
    };

    Fall FallThrough(float rightingSeconds, int jobWorkers)
    {
        Fall seen;
        RunFpsWorld<BodyProbe>(
            "momentum", kFramesPerSecond,
            [&](BodyProbe& probe) {
                probe.Approaches = { Approach{
                    .Name = "no key held", .Start = { 0.0f, 14.9f, 0.0f }, .LeaveTicks = 0, .Return = Hands{} } };
                probe.RightingSeconds = rightingSeconds;
            },
            [&](const BodyProbe& probe) { seen = probe.Seen; }, jobWorkers);
        return seen;
    }
}

TEST(FpsBodyRighting, TheSimulationIsTheSameWithItAndWithoutItInSeriesAndOnWorkers)
{
    constexpr int kWorkers = 3;
    const Fall plain = FallThrough(0.0f, 0);
    EXPECT_EQ(plain.FramesLeaning, 0);
    ASSERT_GT(plain.Ticks.size(), 120u);
    for (const int workers : { 0, kWorkers })
    {
        SCOPED_TRACE(workers);
        const Fall righted = FallThrough(0.3f, workers);
        EXPECT_GT(righted.FramesLeaning, 20);
        EXPECT_TRUE(righted.EndsUpright);
        // Each run ends on a frame, so one may last a tick longer.
        const std::size_t ticks = std::min(plain.Ticks.size(), righted.Ticks.size());
        ASSERT_GT(ticks, 120u);
        EXPECT_EQ(righted.Ticks[ticks - 1].Serial, plain.Ticks[ticks - 1].Serial);
        for (std::size_t tick = 0; tick < ticks; ++tick)
            ASSERT_TRUE(SameBits(righted.Ticks[tick], plain.Ticks[tick])) << tick;
    }
}
#endif
