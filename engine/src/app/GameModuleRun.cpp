#include <app/GameModuleRun.h>

#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>

#include <SDL3/SDL.h>

#ifdef SENCHA_ENABLE_UI
#include <ui/UiService.h>
#endif

#include <utility>

namespace
{
    struct StandInWindow
    {
        Engine* Host = nullptr;

        void FrameUpdate(FrameUpdateContext&)
        {
#ifdef SENCHA_ENABLE_UI
            const EngineWindowConfig& window = Host->Config().Window;
            if (UiService* ui = Host->TryUi(); ui != nullptr && !ui->GetWindowView().has_value())
                ui->SetWindowView(0, UiWindowView{ .Extent = { window.Width, window.Height } });
#endif
        }
    };
}

GameModuleRun::GameModuleRun(const GameModuleRunSettings& settings)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    Module = Loader.Load(settings.Module, &Problem);
    if (!Module.IsValid())
        return;

    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    Module.Instance->OnConfigure(configure);
    if (settings.Window != GameModuleRunWindow::Configured)
        config.Window.GraphicsApi = WindowGraphicsApi::None;
    config.Runtime.ApplicationShell = false;
    config.Runtime.ContentRoots = { settings.ContentRoot };
    if (settings.TargetFps)
        config.Runtime.TargetFps = *settings.TargetFps;
    config.Console.UiEnabled = false;
    if (settings.Adjust)
        settings.Adjust(config);

    ConsoleStartupScript script;
    for (const ConsoleCommandLine& line : settings.Before)
        script.Add(line);
    if (!settings.Map.empty())
        script.Add(ConsoleCommandLine{ .Args = { "map", settings.Map } });
    script.Add(ConsoleCommandLine{ .Args = { "set", "app.exit_after_frames", std::to_string(settings.Frames) } });
    for (const ConsoleCommandLine& line : settings.After)
        script.Add(line);
    Runtime.emplace(std::move(config));
    Runtime->SetStartupScript(std::move(script));
    if (settings.Window == GameModuleRunWindow::StandIn)
        Runtime->Schedule().Register<StandInWindow>().Host = &*Runtime;
}

GameModuleRun::~GameModuleRun()
{
    Shutdown();
}

int GameModuleRun::Run()
{
    return Runtime.has_value() ? Runtime->Run(*Module.Instance) : -1;
}

void GameModuleRun::Shutdown()
{
    if (Runtime.has_value())
        Runtime->Shutdown();
}
