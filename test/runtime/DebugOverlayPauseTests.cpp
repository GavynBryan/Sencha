#include <gtest/gtest.h>

#include "HeadlessDebugOverlay.h"

#include <app/BackRouter.h>
#include <app/EngineSchedule.h>
#include <app/PauseInputSystem.h>
#include <app/PauseState.h>
#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <core/config/EngineConfig.h>
#include <core/json/JsonParser.h>
#include <core/metadata/DataSchema.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputActionState.h>
#include <input/InputActionRegistry.h>
#include <input/InputBindingCache.h>
#include <input/InputContextSet.h>
#include <input/InputProfileData.h>
#include <input/InputRegistration.h>
#include <input/PlatformEventRouter.h>
#include <runtime/RuntimeFrameLoop.h>

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

// What the open debug overlay does to the game behind it, from a key in the
// window to the ticks a frame runs. The frame here is the engine's, in the
// engine's order, with no window or renderer.

namespace
{
constexpr std::uint32_t kGameWindow = 1;

constexpr std::string_view kActionSetJson = R"({
    "actions": [ { "name": "forward", "type": "digital", "scope": "presentation" } ]
})";
constexpr std::string_view kProfileJson = R"({
    "actions": "asset://data/actions.sdata",
    "contexts": [ { "name": "gameplay", "priority": 100, "bindings": [
        { "action": "forward", "control": "key.w" } ] } ]
})";

class DebugOverlayPauseTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        RegisterInputProfileData(Types, Schemas);
        (void)AddDataAsset("asset://data/actions.sdata", kInputActionSetTypeName, kActionSetJson);
        Profile = InputProfileHandle{ AddDataAsset("asset://data/profile.sdata", kInputProfileTypeName, kProfileJson) };

        Partitions.Add(StoragePartitionId::Default());
        RegisterInputMapping(Entities, DataAssets, Profile);
        RegisterInputSystems(Schedule, DataAssets, Console.Logging, &Runtime.GetDiscontinuityBus());
        Schedule.Register<PauseInputSystem>(Pause, Router);
        Schedule.After<PauseInputSystem, InputActionResolveSystem>();
        Schedule.Init();
        Gameplay = Entities.GetResource<InputContextSet>().Activate("gameplay");

        PlatformEvents.AddConsumer("debug_overlay",
                                   [this](const SDL_Event& event) { return Console.Input.HandleEvent(event); });
        OverlayBack = Router.AddConsumer("debug_overlay", BackPriority::Diagnostics,
                                         [this] { return Console.Input.HandleBack(GameWindowFocused); });
        PauseMenu = Router.AddConsumer("pause_menu", BackPriority::Fallback, [this] {
            SetMenuOpen(!MenuOpen);
            return true;
        });

        Runtime.GetWallClock().SetNowSource([this] { return Now; });
        (void)RunFrame();
        (void)RunFrame();
    }

    void TearDown() override
    {
        Entities.GetResource<InputBindingCache>().Clear();
        UnregisterInputProfileData(Types, Schemas);
    }

    // One engine frame. Returns how many fixed ticks it ran.
    int RunFrame(const std::vector<SDL_Event>& events = {})
    {
        Now += std::chrono::milliseconds(20);
        Runtime.BeginFrame();
        for (const SDL_Event& event : events)
            (void)PlatformEvents.Route(event, Input, nullptr);
        Console.Input.EndEventPump();
        Runtime.ResolveLifecycleTransitions();

        const bool takesInput = TakesInput(Console.Input.Mode());
        Pause.Request(PauseSource::Diagnostics, DebugOverlayPauseRequest(takesInput, Config.Console));
        Pause.Apply(Runtime, Entities.TryGetResource<InputContextSet>());
        Runtime.ScheduleFixedTicks();
        PreSimulateContext preSimulate{
            .Config = Config, .Runtime = Runtime, .Input = Input, .Entities = Entities, .Partitions = Partitions
        };
        Schedule.RunPreSimulate(preSimulate);

        int ticks = 0;
        for (; Runtime.CanRunFixedTickThisFrame(); ++ticks)
        {
            (void)Runtime.BeginFixedTick();
            Runtime.EndFixedTick();
        }
        Runtime.BuildPresentationFrame();
        Console.DrawFrame();
        Runtime.EndFrame();
        Input.ClearTransitions();
        return ticks;
    }

    void PressKey(SDL_Scancode scancode, SDL_Keycode key)
    {
        (void)RunFrame({ KeyEvent(SDL_EVENT_KEY_DOWN, kGameWindow, scancode, key) });
        (void)RunFrame({ KeyEvent(SDL_EVENT_KEY_UP, kGameWindow, scancode, key) });
    }
    void PressGrave() { PressKey(SDL_SCANCODE_GRAVE, SDLK_GRAVE); }
    void PressEscape() { PressKey(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE); }

    void SetMenuOpen(bool open)
    {
        MenuOpen = open;
        Pause.Request(PauseSource::Shell, open ? PauseRequest::SuspendSimulation : PauseRequest::None);
    }

    [[nodiscard]] bool ForwardIsHeld()
    {
        const InputActionRegistry* actions = Entities.GetResource<InputBindingCache>().GetActions(Profile);
        return Entities.GetResource<InputActionState>().Frame().Held(actions->Find("forward"));
    }

    [[nodiscard]] bool GameHearsForward()
    {
        (void)RunFrame({ KeyEvent(SDL_EVENT_KEY_DOWN, kGameWindow, SDL_SCANCODE_W, SDLK_W) });
        const bool heard = ForwardIsHeld();
        (void)RunFrame({ KeyEvent(SDL_EVENT_KEY_UP, kGameWindow, SDL_SCANCODE_W, SDLK_W) });
        return heard;
    }

    DataAssetTypeRegistry Types;
    DataSchemaRegistry Schemas;
    DataAssetCache DataAssets;
    InputProfileHandle Profile;
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    InputFrame Input;
    World Entities;
    StoragePartitionSet Partitions;
    HeadlessDebugOverlay Console;
    EngineSchedule Schedule;
    PlatformEventRouter PlatformEvents;
    PauseState Pause;
    BackRouter Router;
    BackConsumerLease OverlayBack;
    BackConsumerLease PauseMenu;
    InputContextLease Gameplay;
    bool GameWindowFocused = true;
    bool MenuOpen = false;
    TimeService::TimePoint Now{};

private:
    DataAssetHandle AddDataAsset(std::string path, std::string_view type, std::string_view json)
    {
        DataAssetCompileResult compiled = Types.Find(type)->Compile(*JsonParse(json));
        EXPECT_TRUE(compiled.IsValid()) << compiled.Error;
        return DataAssets.Register(std::move(path), std::string(type), compiled.Value);
    }
};
} // namespace

TEST_F(DebugOverlayPauseTest, TheGameHearsNoKeysWhileTheOverlayIsOpen)
{
    ASSERT_TRUE(GameHearsForward());
    PressGrave();
    EXPECT_FALSE(GameHearsForward());
    PressGrave();
    EXPECT_TRUE(GameHearsForward());
}

TEST_F(DebugOverlayPauseTest, AKeyPressedAsTheOverlayOpensIsNotHeardByTheGame)
{
    (void)RunFrame({ OverlayToggleKey(SDL_EVENT_KEY_DOWN, kGameWindow),
                     KeyEvent(SDL_EVENT_KEY_DOWN, kGameWindow, SDL_SCANCODE_W, SDLK_W) });
    EXPECT_FALSE(ForwardIsHeld());
}

TEST_F(DebugOverlayPauseTest, TheGameStandsStillWhileTheOverlayIsOpen)
{
    ASSERT_GT(RunFrame(), 0);
    EXPECT_EQ(RunFrame({ OverlayToggleKey(SDL_EVENT_KEY_DOWN, kGameWindow) }), 0);
    EXPECT_EQ(RunFrame(), 0);
    PressGrave();
    EXPECT_GT(RunFrame(), 0);
}

TEST_F(DebugOverlayPauseTest, OpeningWithNoEventPausesToo)
{
    // What console.open does from a command line.
    Console.Debug.Open();
    EXPECT_EQ(RunFrame(), 0);
    EXPECT_FALSE(GameHearsForward());

    Console.Debug.Close();
    EXPECT_GT(RunFrame(), 0);
}

TEST_F(DebugOverlayPauseTest, PauseOnOpenOffLeavesTheWorldRunningAndTheKeysQuiet)
{
    Config.Console.PauseOnOpen = false;
    PressGrave();
    EXPECT_GT(RunFrame(), 0);
    EXPECT_FALSE(GameHearsForward());
}

TEST_F(DebugOverlayPauseTest, ChangingPauseOnOpenInTheOpenConsoleTakesHoldNextFrame)
{
    PressGrave();
    Config.Console.PauseOnOpen = false;
    EXPECT_GT(RunFrame(), 0);
    Config.Console.PauseOnOpen = true;
    EXPECT_EQ(RunFrame(), 0);
}

TEST_F(DebugOverlayPauseTest, ALiveSessionRunsOnBehindTheOverlay)
{
    Pause.SetSessionLive(true);
    EXPECT_GT(RunFrame({ OverlayToggleKey(SDL_EVENT_KEY_DOWN, kGameWindow) }), 0);
    EXPECT_FALSE(GameHearsForward());
}

TEST_F(DebugOverlayPauseTest, EscapeClosesTheOverlayAndOpensNoMenu)
{
    PressGrave();
    PressEscape();
    EXPECT_FALSE(Console.Debug.IsOpen());
    EXPECT_FALSE(MenuOpen);
    EXPECT_GT(RunFrame(), 0);

    PressEscape();
    EXPECT_TRUE(MenuOpen) << "with the overlay closed, Escape is the menu's again";
}

TEST_F(DebugOverlayPauseTest, ClosingTheOverlayOverAMenuResumesNothing)
{
    PressEscape();
    ASSERT_TRUE(MenuOpen);
    PressGrave();

    PressEscape();
    EXPECT_FALSE(Console.Debug.IsOpen());
    EXPECT_TRUE(MenuOpen);
    EXPECT_EQ(RunFrame(), 0);

    PressEscape();
    EXPECT_FALSE(MenuOpen);
    EXPECT_GT(RunFrame(), 0);
}

TEST_F(DebugOverlayPauseTest, TheOverlayKeepsTheGamePausedAfterTheMenuGoes)
{
    PressGrave();
    SetMenuOpen(true);
    (void)RunFrame();
    SetMenuOpen(false);
    EXPECT_EQ(RunFrame(), 0);
    EXPECT_FALSE(GameHearsForward());
}

TEST_F(DebugOverlayPauseTest, EscapeInAnotherWindowLeavesTheOverlayOpen)
{
    PressGrave();
    GameWindowFocused = false;
    PressEscape();
    EXPECT_TRUE(Console.Debug.IsOpen());
}

TEST_F(DebugOverlayPauseTest, AWindowKeptOnScreenPausesNothing)
{
    Console.View.Windows().AddWindow("timing", true);
    Console.View.Windows().LayoutOf("timing").Pinned = true;
    ASSERT_EQ(Console.Input.Mode(), DebugOverlayMode::Passive);
    EXPECT_GT(RunFrame(), 0);
    EXPECT_TRUE(GameHearsForward());
    EXPECT_FALSE(Pause.SuppressesPointerCapture());

    PressGrave();
    EXPECT_EQ(RunFrame(), 0);
    PressGrave();
    EXPECT_GT(RunFrame(), 0);
    EXPECT_FALSE(Pause.SuppressesPointerCapture());
}

TEST_F(DebugOverlayPauseTest, EscapeBesideAWindowKeptOnScreenIsTheMenus)
{
    Console.View.Windows().AddWindow("timing", true);
    Console.View.Windows().LayoutOf("timing").Pinned = true;
    PressEscape();
    EXPECT_TRUE(MenuOpen);
}
