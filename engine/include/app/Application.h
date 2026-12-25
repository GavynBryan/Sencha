#pragma once

#include <app/Engine.h>
#include <app/Game.h>
#include <core/console/ConsoleStartupScript.h>
#include <core/config/EngineConfig.h>

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

//=============================================================================
// Application
//
// Owns process arguments and engine configuration before a game is launched.
// Provides the top-level entry point for configuring and running a Game.
//=============================================================================
class Application
{
public:
    Application(int argumentCount, char** argumentValues);

    [[nodiscard]] int Argc() const { return ArgumentCount; }
    [[nodiscard]] char** Argv() const { return ArgumentValues; }
    [[nodiscard]] const ConsoleStartupScript& StartupCommands() const { return StartupScript; }

    Application& WithEngineConfig(EngineConfig engineConfig);
    bool LoadEngineConfigFile(const char* path, EngineConfigError* error = nullptr);

    EngineConfig& Config() { return Configuration; }
    const EngineConfig& Config() const { return Configuration; }

    template<typename Fn>
    Application& Configure(Fn&& fn)
    {
        std::forward<Fn>(fn)(Configuration);
        return *this;
    }

    // `beforeRun` is handed the engine before the game sees it, for the systems a
    // host adds of its own.
    int Run(Game& game, const std::function<void(Engine&)>& beforeRun = {});

    template<typename TGame, typename... Args>
    int Run(Args&&... args)
    {
        static_assert(std::is_base_of_v<Game, TGame>, "TGame must derive from Game");
        auto game = std::make_unique<TGame>(std::forward<Args>(args)...);

        GameConfigureContext configure{
            .Config = Configuration,
        };
        game->OnConfigure(configure);

        Engine engine(Configuration);
        engine.SetStartupScript(StartupScript);
        const int result = engine.Run(*game);
        game.reset();
        engine.Shutdown();
        return result;
    }

private:
    void RebuildStartupScriptFromConfig();

    int ArgumentCount = 0;
    char** ArgumentValues = nullptr;
    EngineConfig Configuration;
    ConsoleStartupScript ArgvStartupScript;
    ConsoleStartupScript StartupScript;
};
