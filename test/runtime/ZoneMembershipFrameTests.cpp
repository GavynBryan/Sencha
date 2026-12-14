#include <gtest/gtest.h>

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <ecs/World.h>
#include <zone/ZoneMembership.h>

#include <SDL3/SDL.h>

#include <filesystem>
#include <string>

// The membership step in the engine's own frame, on a level with no world manifest, where it never runs.
namespace
{
    class EmptyRoot
    {
    public:
        EmptyRoot()
            : Path(std::filesystem::temp_directory_path() / "sencha-zone-membership-frame-root")
        {
            std::filesystem::remove_all(Path);
            std::filesystem::create_directories(Path);
        }
        ~EmptyRoot()
        {
            std::error_code ec;
            std::filesystem::remove_all(Path, ec);
        }
        [[nodiscard]] std::string String() const { return Path.string(); }

    private:
        std::filesystem::path Path;
    };

    // Seeds the table each tick as a projectile launch does.
    struct LaunchingSystem
    {
        Engine* Host = nullptr;
        int Ticks = 0;
        int Frames = 0;

        void FixedLogic(FixedLogicContext& ctx)
        {
            SeedZoneTraversal(ctx.Entities, ctx.Entities.CreateEntity(), Vec3d::Zero());
            ++Ticks;
        }

        void FrameUpdate(FrameUpdateContext&)
        {
            if (++Frames >= 60)
                Host->RequestExit();
        }
    };

    class LaunchingGame final : public Game
    {
    public:
        explicit LaunchingGame(std::string root) : Root(std::move(root)) {}

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 1000.0;
            ctx.Config.Runtime.ContentRoots = { Root };
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            Launching = &ctx.Schedule.Register<LaunchingSystem>();
            Launching->Host = &GetEngine();
        }

        void OnShutdown(GameShutdownContext&) override
        {
            TicksAtShutdown = Launching->Ticks;
            if (const ZoneTraversalTable* table =
                    GetEngine().World().Entities().TryGetResource<ZoneTraversalTable>())
                PendingAtShutdown = table->Pending();
        }

        std::string Root;
        LaunchingSystem* Launching = nullptr;
        int TicksAtShutdown = 0;
        std::size_t PendingAtShutdown = 0;
    };
}

TEST(ZoneMembershipFrame, SeedsDoNotPileUpWhileNoWorldManifestIsLoaded)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    const EmptyRoot root;
    LaunchingGame game(root.String());

    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    Engine engine(config);
    ASSERT_EQ(engine.Run(game), 0);
    engine.Shutdown();

    ASSERT_GT(game.TicksAtShutdown, 1) << "no fixed tick ran";
    EXPECT_EQ(game.PendingAtShutdown, 0u) << "every launch's seed is still held with no step to read it";
}
