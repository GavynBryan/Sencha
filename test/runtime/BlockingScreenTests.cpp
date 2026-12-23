#include <gtest/gtest.h>

#include <app/BlockingScreen.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>

#include <SDL3/SDL.h>

#include <filesystem>
#include <string>

// A screen that holds the game, in a running engine with no window: the world
// stops while it is held, Back goes to it and nowhere else, and nothing but the
// screen itself lets the game go.

namespace
{
class EmptyRoot
{
public:
    EmptyRoot()
        : Path(std::filesystem::temp_directory_path() / "sencha-blocking-screen-root")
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

struct Record
{
    int TicksBeforeHold = 0;
    int TicksWhileHeld = 0;
    int TicksAfterClose = 0;
    bool BackTaken = false;
    bool BackReachedScreen = false;
    bool StillHeldAfterShellResumed = false;
};

// Waits for a first tick, holds for long enough that several ticks would have run,
// then closes and waits for one more. Frames are a millisecond apart.
struct HoldingSystem
{
    Engine* Host = nullptr;
    Record* Seen = nullptr;
    BlockingScreen Screen;
    int HeldAt = -1;
    int Frames = 0;

    void FixedLogic(FixedLogicContext&)
    {
        if (HeldAt < 0)
            ++Seen->TicksBeforeHold;
        else if (Screen.IsHeld())
            ++Seen->TicksWhileHeld;
        else
            ++Seen->TicksAfterClose;
    }

    void FrameUpdate(FrameUpdateContext&)
    {
        ++Frames;
        if (HeldAt < 0 && Seen->TicksBeforeHold > 0)
        {
            Screen.Hold(*Host, "test.blocking");
            HeldAt = Frames;
        }
        const int held = HeldAt < 0 ? 0 : Frames - HeldAt;
        if (held == 5)
        {
            Seen->BackTaken = Host->Back().Dispatch();
            Seen->BackReachedScreen = Screen.TakeBack();
            Host->Pause().Request(PauseSource::Shell, PauseRequest::None);
        }
        if (held == 100)
        {
            Seen->StillHeldAfterShellResumed = Host->Pause().IsPaused();
            Screen.Close();
        }
        if (Seen->TicksAfterClose > 0 || Frames >= 2000)
            Host->RequestExit();
    }

    void Close() { Screen.Close(); }
};

class HoldingGame final : public Game
{
public:
    explicit HoldingGame(std::string root)
        : Root(std::move(root))
    {
    }

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
        ctx.Config.Runtime.TargetFps = 1000.0;
        ctx.Config.Runtime.ContentRoots = { Root };
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        HoldingSystem& holding = ctx.Schedule.Register<HoldingSystem>();
        holding.Host = &GetEngine();
        holding.Seen = &Seen;
    }

    std::string Root;
    Record Seen;
};
} // namespace

TEST(BlockingScreen, HoldsTheWorldTakesBackAndLetsGoOnlyWhenClosed)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    const EmptyRoot root;
    HoldingGame game(root.String());

    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    Engine engine(config);
    ASSERT_EQ(engine.Run(game), 0);
    engine.Shutdown();

    ASSERT_GT(game.Seen.TicksBeforeHold, 0) << "no fixed tick ran";
    EXPECT_EQ(game.Seen.TicksWhileHeld, 0) << "the world kept running under the screen";
    EXPECT_TRUE(game.Seen.BackTaken);
    EXPECT_TRUE(game.Seen.BackReachedScreen) << "Back went somewhere other than the screen";
    EXPECT_TRUE(game.Seen.StillHeldAfterShellResumed) << "the shell resuming let the game go";
    EXPECT_GT(game.Seen.TicksAfterClose, 0) << "closing the screen did not let the game go";
    EXPECT_FALSE(engine.Pause().IsPaused());
}
