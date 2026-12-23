#include <gtest/gtest.h>

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <ecs/World.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <SDL3/SDL.h>

// In a host without a window or any cooked acoustics, the authored components are all it takes.

namespace
{
struct ReadAfterATick
{
    Engine* Host = nullptr;
    float* Decibels = nullptr;
    int Ticks = 0;

    void FixedLogic(FixedLogicContext& context)
    {
        if (++Ticks < 2)
            return;
        *Decibels = context.Entities.GetResource<AcousticZones>().Volumes.DecibelsBetween({}, { 9.0f, 0.0f, 0.0f });
        Host->RequestExit();
    }
};

class BunkerGame final : public Game
{
public:
    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
        ctx.Config.Runtime.TargetFps = 1000.0;
    }

    void OnStart(GameStartupContext&) override
    {
        World& world = GetEngine().World().Entities();
        const EntityId bunker = world.CreateEntity();
        world.AddComponent<LocalTransform>(bunker, {});
        world.AddComponent<WorldTransform>(bunker, {});
        world.AddComponent<Collider>(bunker, { .Shape = CollisionShape::MakeBox({ 2.0f, 2.0f, 2.0f }), .IsTrigger = true });
        world.AddComponent<AcousticEdge>(bunker, { .Decibels = 25.0f });
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        ReadAfterATick& read = ctx.Schedule.Register<ReadAfterATick>();
        read.Host = &GetEngine();
        read.Decibels = &Decibels;
    }

    float Decibels = 0.0f;
};
} // namespace

TEST(AcousticVolumeFrames, AnEdgeInALevelCountsFromItsFirstTick)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    Application app(0, nullptr);
    BunkerGame game;
    ASSERT_EQ(app.Run(game), 0);
    EXPECT_EQ(game.Decibels, 25.0f);
}
