#include "FpsApproachWalk.h"

#include <core/console/ConsoleService.h>
#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include <bit>
#include <cstdint>
#include <string_view>
#include <vector>

// The fps pawn turned onto a wall from the console, walked and jumped there by its own keys, and set back.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsGravity, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    // A pawn is handed over some ticks into its fall, sooner or later as the level loads, so ticks are counted
    // from when it has stood this many.
    constexpr int kTicksStoodFirst = 30;
    constexpr int kTurnedAtTick = 60;
    constexpr int kWalksFromTick = 180;
    constexpr int kJumpsAtTick = 220;
    constexpr int kStopsAtTick = 300;
    constexpr int kSetBackAtTick = 360;
    constexpr int kEndsAtTick = 480;

    struct Moment
    {
        Vec3d Position;
        Vec3d Velocity;
        Vec3d Up;
        SupportKind Support = SupportKind::None;
    };

    std::uint64_t HashOf(const Moment& moment)
    {
        std::uint64_t hash = 14695981039346656037ull;
        for (const Vec3d& value : { moment.Position, moment.Velocity, moment.Up })
            for (const float component : { value.X, value.Y, value.Z })
                hash = (hash ^ std::bit_cast<std::uint32_t>(component)) * 1099511628211ull;
        return (hash ^ static_cast<std::uint64_t>(moment.Support)) * 1099511628211ull;
    }

    struct GravityProbe
    {
        Engine* Host = nullptr;
        std::vector<Moment> Moments;
        int Stood = 0;
        int Frames = 0;

        void Say(std::string_view line)
        {
            const ConsoleResult said = Host->Console().ExecuteLine(line);
            EXPECT_TRUE(said.Succeeded()) << line << (said.Output.empty() ? "" : ": " + said.Output.front().Text);
        }

        void PostFixed(PostFixedContext& ctx)
        {
            const World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || !world.IsAlive(pawn) || world.TryGet<KinematicState>(pawn) == nullptr)
                return;
            if (Stood < kTicksStoodFirst)
            {
                Stood += world.TryGet<SupportState>(pawn)->Kind == SupportKind::Stable ? 1 : 0;
                return;
            }
            Moments.push_back({ .Position = world.TryGet<LocalTransform>(pawn)->Value.Position,
                                .Velocity = world.TryGet<KinematicState>(pawn)->Velocity,
                                .Up = GravityOf(world, pawn).Up,
                                .Support = world.TryGet<SupportState>(pawn)->Kind });
            if (TicksSinceStanding() == kTurnedAtTick)
                Say("verb entity.gravity.set target=@me up=1,0,0");
            if (TicksSinceStanding() == kSetBackAtTick)
                Say("verb entity.gravity.set target=@me up=0,1,0");
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            Press(ctx.Input, Hands{ .Forward = TicksSinceStanding() >= kWalksFromTick && TicksSinceStanding() < kStopsAtTick,
                                    .Jump = TicksSinceStanding() >= kJumpsAtTick && TicksSinceStanding() < kJumpsAtTick + 4 });
            if (TicksSinceStanding() >= kEndsAtTick || ++Frames > 60000)
                Host->RequestExit();
        }

        [[nodiscard]] int TicksSinceStanding() const { return static_cast<int>(Moments.size()); }
    };

    std::vector<Moment> TurnedWalk(int workers)
    {
        std::vector<Moment> moments;
        RunFpsLevel<GravityProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = "portal_demo" }, kFramesPerSecond, [](GravityProbe&) {},
            [&](const GravityProbe& probe) { moments = probe.Moments; }, workers);
        return moments;
    }
}

TEST(FpsGravity, SetFromTheConsoleThePawnWalksAndJumpsOnAWallAndComesBack)
{
    const std::vector<Moment> moments = TurnedWalk(0);
    ASSERT_GE(moments.size(), static_cast<std::size_t>(kEndsAtTick));
    const Vec3d wallUp(1.0f, 0.0f, 0.0f);

    const Moment& fallen = moments[kWalksFromTick - 1];
    EXPECT_EQ(fallen.Up, wallUp);
    EXPECT_EQ(fallen.Support, SupportKind::Stable) << "it fell to the wall";
    EXPECT_LT(fallen.Position.X, moments[kTurnedAtTick - 1].Position.X - 0.5f);

    const Moment& walked = moments[kJumpsAtTick - 1];
    const Vec3d way = walked.Position - fallen.Position;
    EXPECT_GT((way - wallUp * way.Dot(wallUp)).Magnitude(), 1.0f) << "it walked along the wall";
    EXPECT_NEAR(way.X, 0.0f, 0.05f) << "and stayed on it";

    float highest = 0.0f;
    for (int tick = kJumpsAtTick; tick < kStopsAtTick; ++tick)
        highest = std::max(highest, moments[static_cast<std::size_t>(tick)].Position.X - walked.Position.X);
    EXPECT_GT(highest, 0.4f) << "it jumped off the wall";

    const Moment& stopped = moments[kSetBackAtTick - 1];
    EXPECT_EQ(stopped.Support, SupportKind::Stable) << "it landed back on it";
    EXPECT_LT(stopped.Velocity.Magnitude(), 0.05f);

    const Moment& back = moments.back();
    EXPECT_EQ(back.Up, Vec3d::Up());
    EXPECT_EQ(back.Support, SupportKind::Stable);
    EXPECT_NEAR(back.Position.Y, moments[kTurnedAtTick - 1].Position.Y, 0.05f) << "on the floor it began on";
}

TEST(FpsGravity, OnAWallEveryTickIsTheSameWhateverTheWorkerCount)
{
    const std::vector<Moment> serial = TurnedWalk(0);
    const std::vector<Moment> parallel = TurnedWalk(3);
    ASSERT_GE(serial.size(), static_cast<std::size_t>(kEndsAtTick));
    ASSERT_GE(parallel.size(), static_cast<std::size_t>(kEndsAtTick));
    for (int tick = 0; tick < kEndsAtTick; ++tick)
        ASSERT_EQ(HashOf(serial[static_cast<std::size_t>(tick)]), HashOf(parallel[static_cast<std::size_t>(tick)]))
            << "tick " << tick;
}
#endif
