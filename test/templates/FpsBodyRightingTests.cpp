#include "FpsApproachWalk.h"

#include <app/PresentationPhase.h>
#include <camera/CameraRightingState.h>
#include <core/logging/LoggingProvider.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationLeans.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <vector>

// docs/gameplay/relocation.md, "Righting a body": the simulation of the momentum world's drop, with every
// frame drawn as a host with a window draws it.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsBodyRighting, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    // What hangs from the pawn: a hand, a tip on it, a pack with a history of its own and a strap on that.
    constexpr std::size_t kHung = 4;
    using HungPoses = std::array<Transform3f, kHung>;

    // Every frame is drawn as if it fell here in its tick, so what one leaves for the next tick to read is the
    // same whatever the frames' timing.
    constexpr double kDrawnAt = 0.5;

    struct PawnTick
    {
        Transform3f Local;
        Transform3f World;
        Vec3d Velocity;
        // With the turn a client is told of.
        RelocationSerial Serial;
        // As the tick finds them, where the frame before left them, and as it leaves them.
        HungPoses HungFound;
        HungPoses HungLeft;
    };

    template <typename T>
    bool SameBits(const T& a, const T& b)
    {
        return std::memcmp(&a, &b, sizeof(T)) == 0;
    }

    struct Fall
    {
        // Every tick's, from the one after the pawn was placed.
        std::vector<PawnTick> Ticks;
        int FramesLeaning = 0;
        bool EndsUpright = false;
    };

    // Rights the pawn and extracts every frame, which a run without a window leaves out.
    struct BodyProbe : ApproachProbe
    {
        float RightingSeconds = 0.3f;
        Fall Seen;
        std::vector<EntityId> Hung;
        HungPoses HungFound;
        LoggingProvider Logging;

        [[nodiscard]] HungPoses PosesOfHung(const World& world) const
        {
            HungPoses poses;
            for (std::size_t part = 0; part < Hung.size(); ++part)
                poses[part] = world.TryGet<WorldTransform>(Hung[part])->Value;
            return poses;
        }

        void FixedLogic(FixedLogicContext& ctx)
        {
            HungFound = PosesOfHung(ctx.Entities);
            ApproachProbe::FixedLogic(ctx);
        }

        void PostFixed(PostFixedContext& ctx)
        {
            if (At == Stage::Booting || At == Stage::Placing || At == Stage::Finished)
                return;
            const World& world = ctx.Entities;
            Seen.Ticks.push_back({ .Local = world.TryGet<LocalTransform>(Pawn)->Value,
                                   .World = world.TryGet<WorldTransform>(Pawn)->Value,
                                   .Velocity = world.TryGet<KinematicState>(Pawn)->Velocity,
                                   .Serial = *world.TryGet<RelocationSerial>(Pawn),
                                   .HungFound = HungFound,
                                   .HungLeft = PosesOfHung(world) });
        }

        EntityId HangOn(World& world, EntityId parent, const Vec3d& at)
        {
            const EntityId child = world.CreateEntity(world.GetEntityPartition(parent));
            world.AddComponent(child, LocalTransform{ Transform3f{ at, Quatf::Identity(), Vec3d::One() } });
            world.AddComponent(child, WorldTransform{});
            world.AddComponent(child, Parent{ parent });
            Hung.push_back(child);
            return child;
        }

        void HangParts(World& world)
        {
            const EntityId hand = HangOn(world, Pawn, Vec3d(0.4f, 0.2f, -0.3f));
            (void)HangOn(world, hand, Vec3d(0.0f, 0.0f, -0.6f));
            const EntityId pack = HangOn(world, Pawn, Vec3d(0.0f, 0.3f, 0.3f));
            world.AddComponent(pack, WorldTransformHistory{});
            (void)HangOn(world, pack, Vec3d(0.0f, 0.1f, 0.1f));
        }

        void ExtractRender(RenderExtractContext& ctx)
        {
            const World& world = ctx.Entities;
            const bool leans = std::ranges::all_of(Hung, [&](EntityId part) {
                return world.TryGet<WorldTransform>(part)->Value != PlacedPoseOf(world, part, ctx.Presentation.Alpha);
            });
            Seen.FramesLeaning += leans ? 1 : 0;
            Seen.EndsUpright = !leans;
        }

        void EndFrame(EndFrameContext& ctx)
        {
            World& world = ctx.Entities;
            if (!Pawn.IsValid())
                return;
            if (Hung.empty())
                HangParts(world);
            PresentationTime drawn = ctx.Presentation;
            drawn.SimulationSeconds += (kDrawnAt - drawn.Alpha) * drawn.DeltaSeconds;
            drawn.Alpha = kDrawnAt;
            AdvancePresentationLeans(world, drawn, RightingSeconds, Logging.GetLogger<PresentationLeans>());
            RenderExtractContext extract{ .Config = ctx.Config,
                                          .Runtime = ctx.Runtime,
                                          .Presentation = drawn,
                                          .Entities = world,
                                          .Partitions = ctx.Partitions };
            RunExtractionPhase(Host->Schedule(), extract);
        }
    };

    Fall FallThrough(float rightingSeconds, int jobWorkers)
    {
        Fall seen;
        RunFpsLevel<BodyProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = "momentum" }, kFramesPerSecond,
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
        EXPECT_TRUE(SameBits(righted.Ticks[ticks - 1].Serial, plain.Ticks[ticks - 1].Serial));
        for (std::size_t tick = 0; tick < ticks; ++tick)
        {
            SCOPED_TRACE(tick);
            const PawnTick& a = righted.Ticks[tick];
            const PawnTick& b = plain.Ticks[tick];
            ASSERT_TRUE(SameBits(a.Local, b.Local));
            ASSERT_TRUE(SameBits(a.World, b.World));
            ASSERT_TRUE(SameBits(a.Velocity, b.Velocity));
            ASSERT_TRUE(SameBits(a.Serial, b.Serial));
            for (std::size_t part = 0; part < kHung; ++part)
            {
                ASSERT_TRUE(SameBits(a.HungFound[part], b.HungFound[part])) << "as the tick finds part " << part;
                ASSERT_TRUE(SameBits(a.HungLeft[part], b.HungLeft[part])) << "as the tick leaves part " << part;
            }
        }
    }
}
#endif
