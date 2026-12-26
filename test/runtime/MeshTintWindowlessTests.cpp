// A host with no window draws nothing, and still lets go of the tints that end on it.
#include "EmptyRoot.h"

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <render/MeshTints.h>
#include <time/SimClock.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace
{
constexpr std::uint64_t kHeldForTicks = 3;
constexpr std::uint64_t kEndsAtTick = 12;

struct HoldATintThenLetGo
{
    Engine* Host = nullptr;
    LeaseOwner Holder{};
    std::size_t MostHeld = 0;
    std::size_t HeldAtTheEnd = 0;

    void FrameUpdate(FrameUpdateContext& ctx)
    {
        World& world = ctx.Entities;
        const FixedSimulationLoop& clock = Host->Runtime().GetSimulationClock();
        MeshTints& tints = world.GetResource<MeshTints>();
        const std::uint64_t tick = clock.GetTickIndex();
        if (!Holder.IsSet())
        {
            const EntityId tinted = world.CreateEntity();
            Holder = { .Entity = tinted, .Key = 1 };
            tints.Hold({ .Entity = tinted, .Tint = MeshTint::Of(Vec3d(1.0f, 0.0f, 0.0f), 1.0f, 0.0f), .Envelope = {} }, tick,
                       clock.GetFixedDt(), Holder);
        }
        else if (tick >= kHeldForTicks)
        {
            tints.Release(Holder, tick, clock.GetFixedDt());
        }
        HeldAtTheEnd = tints.HeldCount();
        MostHeld = std::max(MostHeld, HeldAtTheEnd);
        if (tick >= kEndsAtTick)
            Host->RequestExit();
    }
};

class WindowlessGame final : public Game
{
public:
    explicit WindowlessGame(std::string root)
        : Root(std::move(root))
    {
    }

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
        ctx.Config.Runtime.TargetFps = 1000.0;
        ctx.Config.Runtime.ContentRoots = { Root };
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        Tinting = &ctx.Schedule.Register<HoldATintThenLetGo>();
        Tinting->Host = &GetEngine();
    }

    void OnShutdown(GameShutdownContext&) override
    {
        MostHeld = Tinting->MostHeld;
        HeldAtTheEnd = Tinting->HeldAtTheEnd;
    }

    std::size_t MostHeld = 0;
    std::size_t HeldAtTheEnd = 0;

private:
    std::string Root;
    HoldATintThenLetGo* Tinting = nullptr;
};
} // namespace

TEST(MeshTintsWithNoWindow, AHeldOneIsGoneOnceItIsLetGo)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    const EmptyRoot root;
    WindowlessGame game(root.String());
    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);
    Engine engine(config);
    ASSERT_EQ(engine.Run(game), 0);
    engine.Shutdown();

    EXPECT_EQ(game.MostHeld, 1u) << "it was never held";
    EXPECT_EQ(game.HeldAtTheEnd, 0u);
}
