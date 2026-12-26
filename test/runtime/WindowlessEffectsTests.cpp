// A host with no window draws nothing, and still lets go of the effects that end on it.
#include "EmptyRoot.h"

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <attach/AttachedLight.h>
#include <render/MeshTints.h>
#include <time/SimClock.h>
#include <world/transform/TransformComponents.h>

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

struct HoldThenLetGo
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
        AttachedLightState& lights = world.GetResource<AttachedLightState>();
        const std::uint64_t tick = clock.GetTickIndex();
        if (!Holder.IsSet())
        {
            const EntityId worn = world.CreateEntity();
            world.AddComponent(worn, LocalTransform{});
            world.AddComponent(worn, WorldTransform{});
            Holder = { .Entity = worn, .Key = 1 };
            tints.Hold({ .Entity = worn, .Tint = MeshTint::Of(Vec3d(1.0f, 0.0f, 0.0f), 1.0f, 0.0f), .Envelope = {} }, tick,
                       clock.GetFixedDt(), Holder);
            AttachedLightSpec light;
            light.Attachment.Root = worn;
            (void)lights.Hold(world, light, tick, Holder);
        }
        else if (tick >= kHeldForTicks)
        {
            tints.Release(Holder, tick, clock.GetFixedDt());
            lights.Release(Holder, tick, clock.GetFixedDt());
        }
        HeldAtTheEnd = tints.HeldCount() + lights.Count();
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
        Effects = &ctx.Schedule.Register<HoldThenLetGo>();
        Effects->Host = &GetEngine();
    }

    void OnShutdown(GameShutdownContext&) override
    {
        MostHeld = Effects->MostHeld;
        HeldAtTheEnd = Effects->HeldAtTheEnd;
    }

    std::size_t MostHeld = 0;
    std::size_t HeldAtTheEnd = 0;

private:
    std::string Root;
    HoldThenLetGo* Effects = nullptr;
};
} // namespace

TEST(WindowlessEffects, AHeldTintAndAWornLightAreGoneOnceTheyAreLetGo)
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

    EXPECT_EQ(game.MostHeld, 2u) << "the tint and the light were not both held";
    EXPECT_EQ(game.HeldAtTheEnd, 0u);
}
