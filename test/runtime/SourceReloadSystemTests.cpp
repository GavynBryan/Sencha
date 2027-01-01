#include <gtest/gtest.h>
#include "../support/CookedContent.h"

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <assets/hotreload/SourceReloadSystem.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>

// A development host brings its own source reloading: an edit saved while the engine
// runs reaches the world, vocabulary included, and an engine alone watches nothing.
namespace
{
    using Clock = std::chrono::steady_clock;

    void WriteText(const std::filesystem::path& path, std::string_view text)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
    }

    std::string CarpetAbsorbing(float share)
    {
        return std::format(R"({{ "type": "acoustic.materials", "version": 1,
            "data": {{ "surfaces": [ {{ "surface": "Surface.Carpet", "absorbs": {} }} ] }} }})", share);
    }

    class CarpetGame final : public Game
    {
    public:
        explicit CarpetGame(std::filesystem::path root) : Root(std::move(root)) {}

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.HasLocalPlayer = false;
            ctx.Config.Runtime.TargetFps = 1000.0;
            ctx.Config.Runtime.ContentRoots = { Root.string() };
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            if (ReloadsSources)
                ctx.Schedule.Register<SourceReloadSystem>(GetEngine());
            ctx.Schedule.Register<EditThenWatch>(*this);
        }

        [[nodiscard]] float CarpetAbsorbs()
        {
            const World& world = GetEngine().World().Entities();
            const GameplayTagId carpet = world.GetResource<GameplayTagRegistry>().FindTag("Surface.Carpet");
            return AcousticMaterialsOf(world).Of(carpet).Absorbs;
        }

        struct EditThenWatch
        {
            explicit EditThenWatch(CarpetGame& game) : Owner(game) {}

            void FrameUpdate(FrameUpdateContext&)
            {
                if (Edited == Clock::time_point{})
                {
                    Owner.AbsorbsAtFirst = Owner.CarpetAbsorbs();
                    const std::filesystem::path source = Owner.Root / "sound.sdata";
                    const auto written = std::filesystem::last_write_time(source);
                    WriteText(source, CarpetAbsorbing(0.75f));
                    std::filesystem::last_write_time(source, written + std::chrono::seconds(2));
                    Edited = Clock::now();
                }
                Owner.AbsorbsAtLast = Owner.CarpetAbsorbs();
                if (Owner.AbsorbsAtLast != Owner.AbsorbsAtFirst || Clock::now() - Edited > Owner.Patience)
                    Owner.GetEngine().RequestExit();
            }

            CarpetGame& Owner;
            Clock::time_point Edited{};
        };

        std::filesystem::path Root;
        bool ReloadsSources = false;
        std::chrono::milliseconds Patience{ 20000 };
        float AbsorbsAtFirst = 0.0f;
        float AbsorbsAtLast = 0.0f;
    };

    class SourceReloading : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
            std::filesystem::remove_all(Root);
            WriteText(Root / "surfaces.tags.sdata", R"({ "type": "gameplay.tag_declarations", "version": 1,
                "data": { "tags": [ "Surface.Carpet" ] } })");
            WriteText(Root / "sound.sdata", CarpetAbsorbing(0.5f));
            LoggingProvider logging;
            ASSERT_TRUE(RefreshContentManifest(Root, logging.GetLogger<CarpetGame>()));
        }
        void TearDown() override { std::filesystem::remove_all(Root); }

        // Each case its own: ctest runs them side by side.
        std::filesystem::path Root = std::filesystem::temp_directory_path()
            / ("sencha-source-reloading-"
               + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
    };
}

TEST_F(SourceReloading, AnEditSavedWhileTheEngineRunsReachesTheWorld)
{
    CarpetGame game(Root);
    game.ReloadsSources = true;
    EXPECT_EQ(Application(0, nullptr).Run(game), 0);
    EXPECT_FLOAT_EQ(game.AbsorbsAtFirst, 0.5f);
    EXPECT_FLOAT_EQ(game.AbsorbsAtLast, 0.75f);
}

TEST_F(SourceReloading, AnEngineAloneWatchesNothing)
{
    CarpetGame game(Root);
    game.Patience = std::chrono::milliseconds(700); // two of the reloader's intervals
    EXPECT_EQ(Application(0, nullptr).Run(game), 0);
    EXPECT_FLOAT_EQ(game.AbsorbsAtLast, 0.5f);
}
