#pragma once

#include "SteppedFrameClock.h"
#include "TasksOnTheFrame.h"

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/GameModuleLoader.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleStartupScript.h>
#include <world/LevelReference.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>

//=============================================================================
// The FPS module run headless on one of its levels, through the real module
// path, with `Probe` registered on the engine. `prepare` sets the probe up
// before the run and `read` takes what it saw while the engine still exists.
// `adjust` has the last word on the configuration.
//=============================================================================
#if defined(TEST_FPS_MODULE_PATH)
template <typename Probe>
void RunFpsLevel(LevelReference level, double framesPerSecond, const std::function<void(Probe&)>& prepare,
                 const std::function<void(const Probe&)>& read, int jobWorkers = -1,
                 const std::function<void(EngineRuntimeConfig&)>& adjust = {})
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    GameModuleLoader loader;
    std::string problem;
    LoadedModule module = loader.Load(TEST_FPS_MODULE_PATH, &problem);
    if (!module.IsValid())
    {
        ADD_FAILURE() << "module did not load: " << problem;
        return;
    }
    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    module.Instance->OnConfigure(configure);
    config.Window.GraphicsApi = WindowGraphicsApi::None;
    config.Runtime.ApplicationShell = false;
    config.Runtime.ContentRoots = { SENCHA_REPO_ROOT "/templates/fps/assets" };
    config.Runtime.TargetFps = framesPerSecond;
    config.Runtime.JobWorkerCount = jobWorkers;
    // What a probe decides after one tick reaches the next, even at a frame rate no higher than the tick rate.
    config.Runtime.MaxFixedTicksPerFrame = 1;
    TasksOnTheFrame::Configure(config.Runtime);
    if (adjust)
        adjust(config.Runtime);
    const bool tasksHaveThreads = config.Runtime.AsyncTaskThreadCount > 0;
    config.Console.UiEnabled = false;
    config.Debug.ConsoleLogging = false;

    ConsoleStartupScript startup;
    startup.Add(ConsoleCommandLine{ .Args = { level.Kind == LevelKind::World ? "world" : "map", std::move(level.Name) } });
    std::optional<Engine> engine;
    engine.emplace(std::move(config));
    engine->SetStartupScript(std::move(startup));
    StepFramesAtTheTargetRate(*engine);
    if (!tasksHaveThreads)
        TasksOnTheFrame::Register(*engine);
    Probe& probe = engine->Schedule().Register<Probe>();
    probe.Host = &*engine;
    prepare(probe);
    EXPECT_EQ(engine->Run(*module.Instance), 0);
    read(probe);
    engine->Shutdown();
    engine.reset();
}
#endif
