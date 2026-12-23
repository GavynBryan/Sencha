#pragma once

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/LoadedLevel.h>
#include <core/config/EngineConfig.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <utility>

// What a level's collision has put in the world and the shape cache.
struct CollisionCount
{
    std::size_t Colliders = 0;
    std::size_t Shapes = 0;

    bool operator==(const CollisionCount&) const = default;
};

// A headless game whose frames run a test's script until it returns Done, and which then unloads its level.
class ScriptedGame final : public Game
{
public:
    enum class Step
    {
        Again,
        Done,
    };
    using Script = std::function<Step(ScriptedGame&)>;
    using Configure = std::function<void(EngineRuntimeConfig&)>;
    using Start = std::function<void(ScriptedGame&)>;
    using Game::GetEngine;

    ScriptedGame(Configure configure, Script script, Start start)
        : AtConfigure(std::move(configure))
        , Frame(std::move(script))
        , AtStart(std::move(start))
    {
    }

    // Runs one to its end, and says what collision was still there once its level had been unloaded.
    static CollisionCount Run(Configure configure, Script script, Start start = {})
    {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        ScriptedGame game(std::move(configure), std::move(script), std::move(start));
        Application app(0, nullptr);
        EXPECT_EQ(app.Run(game), 0);
        return game.LeftByUnload;
    }

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
        ctx.Config.Runtime.TargetFps = 1000.0;
        AtConfigure(ctx.Config.Runtime);
    }

    // Before the game's systems are registered, so before the engine connects collision.
    void OnStart(GameStartupContext&) override
    {
        if (AtStart)
            AtStart(*this);
    }

    void OnRegisterComponents(ComponentRegistrar& registrar) override { RegisterPhysicsComponents(registrar); }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        RegisterPhysics(ctx.Schedule);
        Physics = ctx.Schedule.Get<PhysicsStepSystem>();
        ctx.Schedule.Register<FrameHook>().Host = this;
    }

    void OnShutdown(GameShutdownContext&) override
    {
        Level().Unload();
        LeftByUnload = CountCollision();
        EXPECT_TRUE(Acoustics() == nullptr || Acoustics()->Count() == 0) << "acoustics outlived their level";
    }

    LoadedLevel& Level() { return GetEngine().Level(); }

    [[nodiscard]] int FramesRun() const { return Frames; }

    // Null when no level this game loaded had any.
    const AcousticZones* Acoustics() { return GetEngine().World().Entities().TryGetResource<AcousticZones>(); }

    CollisionCount CountCollision()
    {
        CollisionCount count{ .Colliders = 0, .Shapes = Physics->GetShapeCache().Count() };
        Query<Read<Collider>> colliders(GetEngine().World().Entities());
        colliders.ForEachChunk([&](auto& chunk) { count.Colliders += chunk.Count(); });
        return count;
    }

private:
    struct FrameHook
    {
        ScriptedGame* Host = nullptr;
        void FrameUpdate(FrameUpdateContext&) { Host->RunFrame(); }
    };

    void RunFrame()
    {
        constexpr int kFrameLimit = 2000;
        const bool stuck = ++Frames > kFrameLimit;
        EXPECT_FALSE(stuck) << "the script never finished";
        if (stuck || Frame(*this) == Step::Done)
        {
            Frame = nullptr;
            GetEngine().RequestExit();
        }
    }

    Configure AtConfigure;
    Script Frame;
    Start AtStart;
    PhysicsStepSystem* Physics = nullptr;
    int Frames = 0;
    CollisionCount LeftByUnload;
};
