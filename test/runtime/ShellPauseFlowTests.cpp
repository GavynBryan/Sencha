#include <gtest/gtest.h>

#include <app/BackRouter.h>
#include <app/EngineSchedule.h>
#include <app/PauseInputSystem.h>
#include <app/PauseState.h>
#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputActionState.h>
#include <input/InputActionVocabulary.h>
#include <core/json/JsonParser.h>
#include <core/metadata/DataSchema.h>
#include <input/InputContextSet.h>
#include <input/InputProfileData.h>
#include <input/InputRegistration.h>
#include <input/ShellInputActions.h>
#include <runtime/RuntimeFrameLoop.h>

#include <SDL3/SDL.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <time/TimeService.h>

// The path from a keypress to a stopped simulation, with no game content of any
// kind: no action set, no profile, no context, no pause code. This is the claim
// the whole design is for -- backing out of gameplay is something a Sencha
// application has, not something each game assembles -- so it is worth a test
// that supplies nothing and still gets it.
//
// The menu itself needs a window and is not here (PauseMenuStackTests drives it
// headless); what is here is everything underneath it.

namespace
{
class ShellFlowFixture : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Partitions.Add(StoragePartitionId::Default());
        Runtime.GetWallClock().SetNowSource([this] { return Now; });

        // Exactly what Engine::Run registers, and nothing a game would add.
        RegisterInputSystems(Schedule, Cache, Logging, &Runtime.GetDiscontinuityBus());
        Schedule.Register<PauseInputSystem>(Pause, Router);
        Schedule.After<PauseInputSystem, InputActionResolveSystem>();
        Schedule.Init();

        // Stands in for the menu's fallback consumer: with nothing open, Back
        // pauses.
        Fallback = Router.AddConsumer("test_shell", BackPriority::Fallback, [this] {
            ++Opened;
            Pause.Request(PauseSource::Shell, PauseRequest::SuspendSimulation);
            return true;
        });
    }

    // One rendered frame, driven the way the loop drives it: advance the
    // clock, take the tick budget, run PreSimulate, then run whatever budget
    // survived it. Returns the ticks that actually ran.
    int RunFrame(double wallSeconds = 1.0 / 60.0)
    {
        Now += std::chrono::duration_cast<TimeService::Clock::duration>(
            std::chrono::duration<double>(wallSeconds));

        Runtime.BeginFrame();
        Runtime.ResolveLifecycleTransitions();
        Pause.Apply(Runtime, WorldState.TryGetResource<InputContextSet>());
        Runtime.ScheduleFixedTicks();

        PreSimulateContext preSimulate{
            .Config = Config,
            .Runtime = Runtime,
            .Input = Input,
            .Entities = WorldState,
            .Partitions = Partitions,
        };
        Schedule.RunPreSimulate(preSimulate);

        int ticks = 0;
        while (Runtime.CanRunFixedTickThisFrame())
        {
            const FixedSimTime time = Runtime.BeginFixedTick();
            FixedLogicContext fixed{
                .Config = Config,
                .Runtime = Runtime,
                .Time = time,
                .Entities = WorldState,
                .Partitions = Partitions,
            };
            Schedule.RunFixedLogic(fixed);
            Runtime.EndFixedTick();
            ++ticks;
        }

        Runtime.BuildPresentationFrame();
        Runtime.EndFrame();

        Input.MouseDeltaX = 0.0f;
        Input.MouseDeltaY = 0.0f;
        Input.ClearTransitions();
        return ticks;
    }

    void SetPad(GamepadButton button, bool down)
    {
        Input.SetButton({ InputControlSource::GamepadButton, static_cast<std::uint16_t>(button) }, down);
    }

    // One frame with `button` pressed, then one with it let go; what fired in
    // the first.
    InputActionValue Tap(GamepadButton button, InputActionId action)
    {
        SetPad(button, true);
        (void)RunFrame();
        const InputActionValue value = WorldState.GetResource<InputActionState>().Frame().Get(action);
        SetPad(button, false);
        (void)RunFrame();
        return value;
    }

    void PressKey(std::uint16_t scancode)
    {
        Input.SetButton({ InputControlSource::Key, static_cast<std::uint16_t>(scancode) }, true);
    }
    void ReleaseKey(std::uint16_t scancode)
    {
        Input.SetButton({ InputControlSource::Key, static_cast<std::uint16_t>(scancode) }, false);
    }

    LoggingProvider Logging;
    DataAssetCache Cache;
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    InputFrame Input;
    World WorldState;
    StoragePartitionSet Partitions;
    EngineSchedule Schedule;
    PauseState Pause;
    BackRouter Router;
    BackConsumerLease Fallback;
    int Opened = 0;
    TimeService::TimePoint Now{};
};

// A game that binds the D-pad and South for play, under its own action names.
class AuthoredPadFixture : public ShellFlowFixture
{
protected:
    void SetUp() override
    {
        ShellFlowFixture::SetUp();
        RegisterInputProfileData(Types, Schemas);
        (void)Cache.Register("asset://data/input_actions.sdata", std::string(kInputActionSetTypeName),
                             Compiled(kInputActionSetTypeName, R"({ "actions": [
                                 { "name": "next_mode", "type": "digital" },
                                 { "name": "jump", "type": "digital" } ] })"));
        const DataAssetHandle profile = Cache.Register(
            "asset://data/input_default.sdata", std::string(kInputProfileTypeName),
            Compiled(kInputProfileTypeName, R"({
                "actions": "asset://data/input_actions.sdata",
                "contexts": [ { "name": "gameplay", "priority": 100, "bindings": [
                    { "action": "next_mode", "control": "gamepad.dpad_up" },
                    { "action": "jump", "control": "gamepad.south" } ] } ] })"));
        RegisterInputMapping(WorldState, Cache, InputProfileHandle{ profile });
        Gameplay = WorldState.GetResource<InputContextSet>().Activate("gameplay");
        ASSERT_EQ(RunFrame(0.0), 0);
        NextMode = Action("next_mode");
        Jump = Action("jump");
    }

    void TearDown() override
    {
        WorldState.GetResource<InputBindingCache>().Clear();
        UnregisterInputProfileData(Types, Schemas);
    }

    std::shared_ptr<const void> Compiled(std::string_view type, std::string_view json)
    {
        const DataAssetCompileResult result = Types.Find(type)->Compile(*JsonParse(json));
        EXPECT_TRUE(result.IsValid()) << result.Error;
        return result.Value;
    }

    InputActionId Action(std::string_view name) const
    {
        return WorldState.GetResource<InputActionVocabulary>().Actions->Find(name);
    }

    static InputActionId Shell(ShellAction action)
    {
        return InputActionRegistry::IdAt(static_cast<std::size_t>(action));
    }

    DataAssetTypeRegistry Types;
    DataSchemaRegistry Schemas;
    InputContextLease Gameplay;
    InputActionId NextMode;
    InputActionId Jump;
};
}

TEST_F(ShellFlowFixture, EscapePausesAGameThatShipsNoInputContent)
{
    // The first frame establishes the clock baseline and covers no time.
    ASSERT_EQ(RunFrame(0.0), 0);
    // Then enough wall time for the accumulator to be emitting ticks.
    ASSERT_GT(RunFrame(1.0 / 30.0), 0);
    ASSERT_EQ(Opened, 0);

    PressKey(SDL_SCANCODE_ESCAPE);
    const int ticksOnTheEscapeFrame = RunFrame(1.0 / 30.0);

    EXPECT_EQ(Opened, 1) << "Escape reached nothing: the shell's own action did not resolve";
    EXPECT_TRUE(Pause.IsPaused());

    // The contract, literally: once a frame recognises the request, no further
    // gameplay simulation begins.
    EXPECT_EQ(ticksOnTheEscapeFrame, 0)
        << "the frame that recognised the pause ran its already-budgeted ticks anyway";
    EXPECT_TRUE(Runtime.IsSimulationSuspended());
}

TEST_F(ShellFlowFixture, APausedSimulationRunsNoFurtherTicks)
{
    ASSERT_EQ(RunFrame(0.0), 0);
    PressKey(SDL_SCANCODE_ESCAPE);
    (void)RunFrame();
    ReleaseKey(SDL_SCANCODE_ESCAPE);

    int ticks = 0;
    for (int frame = 0; frame < 30; ++frame)
        ticks += RunFrame();
    EXPECT_EQ(ticks, 0) << "a suspended simulation kept advancing";
}

TEST_F(ShellFlowFixture, ResumingRunsNoCatchUpBurst)
{
    ASSERT_EQ(RunFrame(0.0), 0);
    PressKey(SDL_SCANCODE_ESCAPE);
    (void)RunFrame();
    ReleaseKey(SDL_SCANCODE_ESCAPE);

    // A long stay in the menu. Wall time passes; simulated time must not owe
    // any of it back.
    for (int frame = 0; frame < 60; ++frame)
        (void)RunFrame();

    Pause.Request(PauseSource::Shell, PauseRequest::None);
    // One frame's worth of wall time is two ticks at 60 Hz. The menu was up for
    // a second: a catch-up burst would be sixty, and the per-frame cap would
    // still let four through.
    const int afterResume = RunFrame(1.0 / 30.0);
    EXPECT_GE(afterResume, 1) << "the simulation did not start again";
    EXPECT_LE(afterResume, 2)
        << "resuming replayed the time the menu was up as a catch-up burst";
}

TEST_F(ShellFlowFixture, BackTakenBySomethingElseDoesNotStopTheFrame)
{
    // Back is not a synonym for pause. An inventory closing on it must leave
    // the frame simulating, which is why cancellation follows the suspension
    // rather than the keystroke.
    int inventoryClosed = 0;
    BackConsumerLease inventory = Router.AddConsumer("inventory", BackPriority::Surface,
        [&inventoryClosed] { ++inventoryClosed; return true; });

    ASSERT_EQ(RunFrame(0.0), 0);
    ASSERT_GT(RunFrame(1.0 / 30.0), 0);
    PressKey(SDL_SCANCODE_ESCAPE);
    const int ticks = RunFrame(1.0 / 30.0);

    EXPECT_EQ(inventoryClosed, 1);
    EXPECT_EQ(Opened, 0) << "the shell opened behind a consumer that had taken Back";
    EXPECT_FALSE(Pause.IsPaused());
    EXPECT_GT(ticks, 0) << "closing an inventory turned the frame into a zero-tick frame";
}

TEST_F(ShellFlowFixture, EscapeInALiveSessionDropsNoTicks)
{
    Pause.SetSessionLive(true);
    ASSERT_EQ(RunFrame(0.0), 0);
    ASSERT_GT(RunFrame(1.0 / 30.0), 0);

    PressKey(SDL_SCANCODE_ESCAPE);
    EXPECT_GT(RunFrame(1.0 / 30.0), 0) << "opening a menu stopped everyone else's match for a frame";
    EXPECT_TRUE(Pause.IsPaused());
}

TEST_F(AuthoredPadFixture, InPlayTheDpadAndSouthAreTheGamesAndBackStillPauses)
{
    ASSERT_TRUE(NextMode.IsValid());
    EXPECT_TRUE(Tap(GamepadButton::DpadUp, NextMode).WasFired());
    EXPECT_FALSE(Tap(GamepadButton::DpadUp, Shell(ShellAction::Up)).WasFired())
        << "the shell's Up fired in play, beside the game's binding";
    EXPECT_TRUE(Tap(GamepadButton::South, Jump).WasFired());
    EXPECT_FALSE(Tap(GamepadButton::South, Shell(ShellAction::Accept)).WasFired());

    PressKey(SDL_SCANCODE_ESCAPE);
    (void)RunFrame();
    ReleaseKey(SDL_SCANCODE_ESCAPE);
    EXPECT_EQ(Opened, 1);
    EXPECT_TRUE(Pause.IsPaused());
}

TEST_F(AuthoredPadFixture, WhileTheShellOwnsInputTheyAreTheMenusUntilItLetsGo)
{
    PressKey(SDL_SCANCODE_ESCAPE);
    (void)RunFrame();
    ReleaseKey(SDL_SCANCODE_ESCAPE);
    ASSERT_TRUE(Pause.IsPaused());

    for (const auto& [button, action] : { std::pair{ GamepadButton::DpadUp, ShellAction::Up },
                                          std::pair{ GamepadButton::DpadDown, ShellAction::Down },
                                          std::pair{ GamepadButton::DpadLeft, ShellAction::Left },
                                          std::pair{ GamepadButton::DpadRight, ShellAction::Right },
                                          std::pair{ GamepadButton::South, ShellAction::Accept } })
        EXPECT_TRUE(Tap(button, Shell(action)).WasFired()) << ShellActionName(action);
    EXPECT_FALSE(Tap(GamepadButton::DpadUp, NextMode).WasFired()) << "play's binding fired behind the menu";

    Pause.Request(PauseSource::Shell, PauseRequest::None);
    (void)RunFrame();
    EXPECT_TRUE(Tap(GamepadButton::DpadUp, NextMode).WasFired()) << "resuming did not give the D-pad back";
    EXPECT_FALSE(Tap(GamepadButton::DpadUp, Shell(ShellAction::Up)).WasFired());
}
