#include "FpsLevelRun.h"

#include <ecs/World.h>
#include <navigation/NavAgentRequests.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <utility>

// An agent walking the navigation cooked beside a level, loaded the way a game loads it.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsNavigation, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
namespace
{
    // nav_corner is an L: a hall along +X at Z 0 to 3, then an arm along -Z at X 9 to 12.
    constexpr const char* kLevel = "levels/nav_corner";
    const Vec3d kUpTheArm{ 10.5f, 0.0f, -5.0f };
    // Round the corner is 13.5 metres. Straight there, through the wall, is 11.
    constexpr float kShortestWayRound = 12.5f;
    // Past this a run has stalled: half a minute of frames for a five-second walk.
    constexpr int kFrameLimit = 30 * 60;

    struct WalkerProbe
    {
        Engine* Host = nullptr;
        EntityId Walker;
        NavRequestId Order;
        NavRequestState State;
        Vec3d End = Vec3d::Zero();
        float RouteLength = 0.0f;
        int Frames = 0;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            if (!world.IsAlive(Walker))
                std::as_const(world).ForEachComponent<NavAgent>([&](EntityId entity, const NavAgent&) { Walker = entity; });
            else if (!Order.IsValid())
                Order = RequestNavigation(world, Walker, NavDestination::AtPoint(kUpTheArm));
            else
                Watch(world);

            const bool ended = State.Phase == NavAgentPhase::Arrived || State.Phase == NavAgentPhase::Failed;
            if (ended || ++Frames > kFrameLimit)
                Host->RequestExit();
        }

        void Watch(const World& world)
        {
            State = ReadNavigation(world, Walker, Order);
            End = world.TryGet<LocalTransform>(Walker)->Value.Position;
            RouteLength = std::max(RouteLength, world.TryGet<NavAgentProgress>(Walker)->Remaining);
        }
    };
}

TEST(FpsNavigation, AnAgentWalksRoundACornerOnTheNavigationItsLevelWasCookedWith)
{
    WalkerProbe seen;
    RunFpsLevel<WalkerProbe>(LevelReference{ .Kind = LevelKind::Scene, .Name = kLevel }, 60.0, [](WalkerProbe&) {},
                             [&](const WalkerProbe& probe) { seen = probe; });

    ASSERT_TRUE(seen.Order.IsValid()) << "the level's agent never appeared";
    EXPECT_EQ(seen.State.Phase, NavAgentPhase::Arrived) << NavEnumName(seen.State.Failure);
    EXPECT_GT(seen.RouteLength, kShortestWayRound) << "the route it was given does not go round the wall";
    EXPECT_LT(std::hypot(seen.End.X - kUpTheArm.X, seen.End.Z - kUpTheArm.Z), 0.75f);
}
#endif
