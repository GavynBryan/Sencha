#include <app/GameHost.h>

#include <app/Engine.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/GameModuleLoader.h>
#include <assets/runtime/ContentRoot.h>
#include <core/console/ConsoleStartupScript.h>
#include <platform/UserPaths.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace
{
    volatile std::sig_atomic_t StopRequested = 0;

    extern "C" void OnStopSignal(int) { StopRequested = 1; }

    // Turns the signals that ask a process to stop into StopRequested while it lives.
    class StopSignals
    {
    public:
        StopSignals()
        {
            StopRequested = 0;
            Interrupt = std::signal(SIGINT, OnStopSignal);
            Terminate = std::signal(SIGTERM, OnStopSignal);
#if !defined(_WIN32)
            // The kernel would stop a host in the background the first time it read its terminal.
            TerminalRead = std::signal(SIGTTIN, SIG_IGN);
#endif
        }
        ~StopSignals()
        {
            std::signal(SIGINT, Interrupt);
            std::signal(SIGTERM, Terminate);
#if !defined(_WIN32)
            std::signal(SIGTTIN, TerminalRead);
#endif
        }
        StopSignals(const StopSignals&) = delete;
        StopSignals& operator=(const StopSignals&) = delete;

    private:
        using Handler = void (*)(int);
        Handler Interrupt = SIG_DFL;
        Handler Terminate = SIG_DFL;
#if !defined(_WIN32)
        Handler TerminalRead = SIG_DFL;
#endif
    };

    // -1 for a process started with its input closed.
    int StandardInput()
    {
#if defined(_WIN32)
        return -1;
#else
        return ::fcntl(STDIN_FILENO, F_GETFD) != -1 ? STDIN_FILENO : -1;
#endif
    }

    void ConfigureUnattended(EngineConfig& config)
    {
        config.Window.GraphicsApi = WindowGraphicsApi::None;
        config.Console.UiEnabled = false;
        config.Runtime.ApplicationShell = false;
        config.Runtime.HasLocalPlayer = false;
        // No display paces it. Two frames a tick keep a peer's command from waiting more than half a tick.
        config.Runtime.TargetFps = 2.0 * config.Runtime.FixedTickRate;
    }

    bool IsThere(const std::string& root)
    {
        std::error_code unreadable;
        return IsPackageFile(root) ? std::filesystem::is_regular_file(root, unreadable)
                                   : std::filesystem::is_directory(root, unreadable);
    }

    int RunModule(Game& game, EngineConfig config, const ConsoleStartupScript& commands,
                  const std::function<void(Engine&)>& beforeRun)
    {
        Engine engine(std::move(config));
        engine.SetStartupScript(commands);
        if (beforeRun)
            beforeRun(engine);
        return engine.Run(game);
    }
}

EngineConfig ConfigureGameHost(Game& game, const LaunchDescriptor& launch, const HostArguments& arguments)
{
    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    if (launch.App.has_value())
        config.App = *launch.App;
    config.Runtime.ContentRoots = launch.ContentRoots;
    const std::string data = (UserDataDirectory() / "sencha").string();
    config.Console.SettingsRoot = ResolveSettingsRoot(arguments, (UserConfigDirectory() / "sencha").string());
    config.Runtime.SavesRoot = ResolveSavesRoot(arguments, data);
    config.Debug.LogRoot = ResolveLogRoot(arguments, data);
    ApplyEnvironmentOverrides(config);
    if (arguments.Headless)
        ConfigureUnattended(config);
    return config;
}

int RunGameHost(const LaunchDescriptor& launch, int argc, char** argv, const std::function<void(Engine&)>& beforeRun)
{
    const HostArguments arguments = TakeHostArguments(argc, argv);
    if (const auto missing = std::ranges::find_if_not(launch.ContentRoots, IsThere); missing != launch.ContentRoots.end())
    {
        std::fprintf(stderr, "Sencha: there is no content at '%s'\n", missing->c_str());
        return 1;
    }

    GameModuleLoader loader;
    std::string error;
    LoadedModule module = loader.Load(launch.Module, &error);
    if (!module.IsValid())
    {
        std::fprintf(stderr, "Sencha: %s\n", error.c_str());
        return 1;
    }

    EngineConfig config = ConfigureGameHost(*module.Instance, launch, arguments);
    std::optional<StopSignals> signals;
    if (arguments.Headless)
    {
        signals.emplace();
        config.Runtime.HostExitFlag = &StopRequested;
        config.Console.CommandFd = StandardInput();
    }
    // The engine is gone before the module, whose code its registrations point into.
    const int result =
        RunModule(*module.Instance, std::move(config), ConsoleStartupScript::FromArgv(argc, argv), beforeRun);
    loader.Unload(module);
    return result;
}
