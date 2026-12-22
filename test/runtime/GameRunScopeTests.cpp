#include <gtest/gtest.h>

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/GameServices.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>

#include <filesystem>
#include <span>
#include <string>
#include <vector>

// What a game makes for a run ends with the run, with no OnShutdown of its own:
// its systems and services close in reverse order, its console entries and
// options rows go, and the next run on the same engine starts clean.
namespace
{
    using CloseOrder = std::vector<std::string>;
    constexpr const char* kSetting = "test.run_scope_setting";

    struct Shared
    {
        explicit Shared(CloseOrder& closed) : Closed(closed) {}
        void Close() { Closed.push_back("shared"); }
        CloseOrder& Closed;
    };

    struct Dependent
    {
        explicit Dependent(Shared& shared) : Uses(shared) {}
        void Close() { Uses.Closed.push_back("dependent"); }
        Shared& Uses;
    };

    struct OneFrame
    {
        OneFrame(Engine& engine, Shared& shared) : Host(engine), Uses(shared) {}
        void FrameUpdate(FrameUpdateContext&) { Host.StopImmediately(); }
        void Close() { Uses.Closed.push_back("system"); }
        Engine& Host;
        Shared& Uses;
    };

    class TidyGame final : public Game
    {
    public:
        void OnStart(GameStartupContext&) override
        {
            Engine& engine = GetEngine();
            Common = &engine.Services().Add<Shared>(Closed);
            engine.Services().Add<Dependent>(*Common);
            Registered = engine.Console().Registry().RegisterCommand(
                { .Name = "test.run_scope",
                  .Owner = "test",
                  .Callback = [](ConsoleExecutionContext&, std::span<const std::string>) { return ConsoleResult{}; } });
#ifdef SENCHA_ENABLE_UI
            ConsoleRegistry& console = engine.Console().Registry();
            (void)console.RegisterCVar({ .Name = kSetting, .Owner = "test", .Type = CVarType::Bool,
                                         .DefaultValue = false, .CurrentValue = false });
            for (const UiRow& row : engine.Options().Present(console).Rows)
                RowLeftOver = RowLeftOver || row.Key == kSetting;
            engine.Options().RegisterRows("test", "game", { { .Label = "Kept", .CVar = kSetting } });
            RowOffered = engine.Options().OffersAny(console);
#endif
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            ctx.Schedule.Register<OneFrame>(GetEngine(), *Common);
        }

        CloseOrder Closed;
        Shared* Common = nullptr;
        bool Registered = false;
        bool RowOffered = false;
        bool RowLeftOver = false;
    };
}

TEST(GameRunScope, WhatAGameMakesForARunEndsWithItAndTheNextRunStartsClean)
{
    const std::filesystem::path root = std::filesystem::path(::testing::TempDir()) / "sencha_run_scope_test";
    std::filesystem::create_directories(root);
    EngineConfig config;
    config.App.Name = "RunScopeTest";
    config.Window.GraphicsApi = WindowGraphicsApi::None;
    config.Runtime.ContentRoots = { root.generic_string() };
    config.Runtime.HasLocalPlayer = false;
    config.Console.UiEnabled = false;

    Engine engine(config);
    for (const char* run : { "first", "second" })
    {
        SCOPED_TRACE(run);
        TidyGame game;
        ASSERT_EQ(engine.Run(game), 0);
        EXPECT_TRUE(game.Registered) << "the last run's command was still registered";
        EXPECT_TRUE(game.RowOffered);
        EXPECT_FALSE(game.RowLeftOver) << "the last run's options row was still there";
        EXPECT_EQ(game.Closed, (CloseOrder{ "system", "dependent", "shared" }));
        EXPECT_EQ(engine.Console().Registry().FindCommand("test.run_scope"), nullptr);
        engine.Shutdown();
        EXPECT_EQ(game.Closed.size(), 3u) << "something closed twice";
    }
    std::filesystem::remove_all(root);
}
