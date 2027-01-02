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
#include <format>
#include <optional>
#include <string>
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

    int RunModule(Game& game, EngineConfig config, const ConsoleStartupScript& commands, const HostProgram& program)
    {
        const std::string name = config.App.Name;
        const std::string logs = config.Debug.LogRoot;
        Engine engine(std::move(config));
        engine.SetStartupScript(commands);
        if (program.BeforeRun)
            program.BeforeRun(engine);
        const int result = engine.Run(game);
        if (result != 0)
            program.ReportFailure(logs.empty() ? std::format("{} ended with an error.", name)
                                               : std::format("{} ended with an error. Its log is under '{}'.", name, logs));
        return result;
    }
}

void PrintLaunchFailure(const std::string& why)
{
    std::fprintf(stderr, "Sencha: %s\n", why.c_str());
}

EngineConfig ConfigureGameHost(Game& game, const LaunchDescriptor& launch, const HostArguments& arguments,
                               std::string_view programBuild)
{
    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    if (launch.App.has_value())
        config.App = *launch.App;
    if (config.App.Build.empty())
        config.App.Build = programBuild;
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

int RunGameHost(const LaunchDescriptor& launch, int argc, char** argv, const HostProgram& program)
{
    const HostArguments arguments = TakeHostArguments(argc, argv);
    if (const auto missing = std::ranges::find_if_not(launch.ContentRoots, ContentRootExists); missing != launch.ContentRoots.end())
    {
        program.ReportFailure(std::format("there is no content at '{}'", *missing));
        return 1;
    }

    GameModuleLoader loader;
    std::string error;
    LoadedModule module = loader.Load(launch.Module, &error);
    if (!module.IsValid())
    {
        program.ReportFailure(error);
        return 1;
    }

    EngineConfig config = ConfigureGameHost(*module.Instance, launch, arguments, program.Build);
    std::optional<StopSignals> signals;
    if (arguments.Headless)
    {
        signals.emplace();
        config.Runtime.HostExitFlag = &StopRequested;
        config.Console.CommandFd = StandardInput();
    }
    // The engine is gone before the module, whose code its registrations point into.
    const int result =
        RunModule(*module.Instance, std::move(config), ConsoleStartupScript::FromArgv(argc, argv), program);
    loader.Unload(module);
    return result;
}
