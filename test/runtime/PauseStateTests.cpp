#include <gtest/gtest.h>

#include <app/PauseState.h>
#include <core/config/ConsoleConfig.h>
#include <input/InputBindings.h>
#include <input/InputContextSet.h>
#include <runtime/RuntimeFrameLoop.h>

#include <cstdint>
#include <vector>

// What a pause does to input, the pointer and the clock, on its own: no menu, no
// overlay and no documents.

namespace
{
// A profile with one gameplay context and the shell's, which is the shape every
// compiled profile has.
BoundInputProfile TwoContextProfile()
{
    BoundInputProfile profile;

    InputContextDefinition shell;
    shell.Name = "ui";
    shell.Priority = 1'000'000;
    shell.Shell = InputShellContext::Always;
    profile.Contexts.push_back(std::move(shell));

    InputContextDefinition gameplay;
    gameplay.Name = "gameplay";
    gameplay.Priority = 100;
    profile.Contexts.push_back(std::move(gameplay));

    return profile;
}

struct ActiveContexts
{
    bool Shell = false;
    bool Gameplay = false;
};

ActiveContexts ActiveIn(const InputContextSet& contexts, const BoundInputProfile& profile)
{
    std::vector<std::uint8_t> mask;
    contexts.BuildActiveMask(profile, mask);
    return { .Shell = mask[0] != 0, .Gameplay = mask[1] != 0 };
}

class PauseStateTest : public ::testing::Test
{
protected:
    void AskFor(PauseSource source, PauseRequest request)
    {
        Pause.Request(source, request);
        Pause.Apply(Runtime, &Contexts);
    }

    void SetSessionLive(bool live)
    {
        Pause.SetSessionLive(live);
        Pause.Apply(Runtime, &Contexts);
    }

    // Starts the next frame's ticks, and says whether the simulation was told that
    // time had stopped for it.
    bool NextFrameSeesAPauseEnd()
    {
        bool seen = false;
        const auto token = Runtime.GetDiscontinuityBus().Subscribe([&seen](const FrameDiscontinuityEvent& event) {
            seen |= event.Reason == TemporalDiscontinuityReason::SimulationPause;
        });
        Runtime.BeginFrame();
        Runtime.ScheduleFixedTicks();
        Runtime.EndFrame();
        Runtime.GetDiscontinuityBus().Unsubscribe(token);
        return seen;
    }

    RuntimeFrameLoop Runtime;
    InputContextSet Contexts;
    PauseState Pause;
};
} // namespace

TEST_F(PauseStateTest, NothingIsPausedUntilSomebodyAsks)
{
    Pause.Apply(Runtime, &Contexts);
    EXPECT_FALSE(Pause.IsPaused());
    EXPECT_FALSE(Contexts.IsSuspended());
    EXPECT_FALSE(Runtime.IsSimulationSuspended());
}

TEST_F(PauseStateTest, PausingSuspendsGameplayControlsAndLeavesTheShellsAlone)
{
    const BoundInputProfile profile = TwoContextProfile();
    const InputContextLease gameplay = Contexts.Activate("gameplay");
    Contexts.ApplyPending();
    ASSERT_TRUE(ActiveIn(Contexts, profile).Gameplay);

    AskFor(PauseSource::Shell, PauseRequest::SuspendSimulation);
    EXPECT_FALSE(ActiveIn(Contexts, profile).Gameplay);
    EXPECT_TRUE(ActiveIn(Contexts, profile).Shell) << "the action that resumes went quiet";

    AskFor(PauseSource::Shell, PauseRequest::None);
    EXPECT_TRUE(ActiveIn(Contexts, profile).Gameplay);
    EXPECT_TRUE(gameplay.IsValid()) << "the holder's lease was taken from it";
}

TEST_F(PauseStateTest, PauseNeverWritesTheTimescale)
{
    Runtime.SetSimulationTimescale(0.5f);
    AskFor(PauseSource::Shell, PauseRequest::SuspendSimulation);
    EXPECT_FLOAT_EQ(Runtime.GetSimulationTimescale(), 0.5f);
    EXPECT_TRUE(Runtime.IsSimulationSuspended());

    // Somebody changes the rate while the world is stopped.
    Runtime.SetSimulationTimescale(0.75f);

    AskFor(PauseSource::Shell, PauseRequest::None);
    EXPECT_FALSE(Runtime.IsSimulationSuspended());
    EXPECT_FLOAT_EQ(Runtime.GetSimulationTimescale(), 0.75f) << "resuming reverted a rate it never owned";
}

TEST_F(PauseStateTest, InputOnlyLeavesTheSimulationRunning)
{
    AskFor(PauseSource::Diagnostics, PauseRequest::InputOnly);
    EXPECT_TRUE(Pause.IsPaused());
    EXPECT_TRUE(Contexts.IsSuspended()) << "local controls kept driving the world";
    EXPECT_FALSE(Runtime.IsSimulationSuspended());
}

TEST_F(PauseStateTest, EitherOfTwoPausesOutlivesTheOther)
{
    const PauseSource sources[] = { PauseSource::Shell, PauseSource::Diagnostics };
    for (const PauseSource closedFirst : sources)
    {
        const PauseSource closedLast =
            closedFirst == PauseSource::Shell ? PauseSource::Diagnostics : PauseSource::Shell;
        AskFor(PauseSource::Shell, PauseRequest::SuspendSimulation);
        AskFor(PauseSource::Diagnostics, PauseRequest::SuspendSimulation);

        AskFor(closedFirst, PauseRequest::None);
        EXPECT_TRUE(Contexts.IsSuspended());
        EXPECT_TRUE(Runtime.IsSimulationSuspended());
        EXPECT_FALSE(NextFrameSeesAPauseEnd());

        AskFor(closedLast, PauseRequest::None);
        EXPECT_FALSE(Contexts.IsSuspended());
        EXPECT_FALSE(Runtime.IsSimulationSuspended());
        EXPECT_TRUE(NextFrameSeesAPauseEnd());
    }
}

TEST_F(PauseStateTest, TheSimulationRunsAgainWhenOnlyAnInputPauseIsLeft)
{
    AskFor(PauseSource::Shell, PauseRequest::SuspendSimulation);
    AskFor(PauseSource::Diagnostics, PauseRequest::InputOnly);
    EXPECT_TRUE(Runtime.IsSimulationSuspended());

    AskFor(PauseSource::Shell, PauseRequest::None);
    EXPECT_FALSE(Runtime.IsSimulationSuspended());
    EXPECT_TRUE(NextFrameSeesAPauseEnd()) << "input gathered during the pause was kept";
    EXPECT_TRUE(Contexts.IsSuspended());
}

TEST_F(PauseStateTest, ASourceCanChangeWhatItAsksForWhilePaused)
{
    AskFor(PauseSource::Diagnostics, PauseRequest::SuspendSimulation);
    AskFor(PauseSource::Diagnostics, PauseRequest::InputOnly);
    EXPECT_FALSE(Runtime.IsSimulationSuspended());
    AskFor(PauseSource::Diagnostics, PauseRequest::SuspendSimulation);
    EXPECT_TRUE(Runtime.IsSimulationSuspended());
}

TEST_F(PauseStateTest, ALiveSessionIsNeverFrozenByEitherSource)
{
    SetSessionLive(true);
    for (const PauseSource source : { PauseSource::Shell, PauseSource::Diagnostics })
    {
        AskFor(source, PauseRequest::SuspendSimulation);
        EXPECT_TRUE(Contexts.IsSuspended());
        EXPECT_FALSE(Runtime.IsSimulationSuspended());
    }
}

TEST_F(PauseStateTest, ASessionThatStartsWhilePausedRestartsTheSimulation)
{
    AskFor(PauseSource::Shell, PauseRequest::SuspendSimulation);
    ASSERT_TRUE(Runtime.IsSimulationSuspended());

    SetSessionLive(true);
    EXPECT_FALSE(Runtime.IsSimulationSuspended());
    EXPECT_TRUE(NextFrameSeesAPauseEnd());
    EXPECT_TRUE(Contexts.IsSuspended()) << "the menu is still up";

    SetSessionLive(false);
    EXPECT_TRUE(Runtime.IsSimulationSuspended()) << "the session ended with the menu still up";
}

TEST_F(PauseStateTest, LeavingDoesNotClearASuspensionItNeverApplied)
{
    Runtime.SetSimulationSuspended(true);
    AskFor(PauseSource::Shell, PauseRequest::InputOnly);
    AskFor(PauseSource::Shell, PauseRequest::None);
    EXPECT_TRUE(Runtime.IsSimulationSuspended()) << "resuming lifted a suspension nobody here applied";
}

TEST_F(PauseStateTest, AWorldWithNoInputContextsStillStops)
{
    Pause.Request(PauseSource::Diagnostics, PauseRequest::SuspendSimulation);
    Pause.Apply(Runtime, nullptr);
    EXPECT_TRUE(Runtime.IsSimulationSuspended());

    // The set appears later, with the pause still on.
    Pause.Apply(Runtime, &Contexts);
    EXPECT_TRUE(Contexts.IsSuspended());
}

TEST_F(PauseStateTest, PointerCaptureIsSuppressedExactlyWhilePaused)
{
    EXPECT_FALSE(Pause.SuppressesPointerCapture());
    AskFor(PauseSource::Diagnostics, PauseRequest::InputOnly);
    EXPECT_TRUE(Pause.SuppressesPointerCapture());
    AskFor(PauseSource::Diagnostics, PauseRequest::None);
    EXPECT_FALSE(Pause.SuppressesPointerCapture());
}

TEST(DebugOverlayPauseRequest, PausesOnOpenUnlessTheConsoleSaysNot)
{
    EngineConsoleConfig console;
    EXPECT_EQ(DebugOverlayPauseRequest(false, console), PauseRequest::None);
    EXPECT_EQ(DebugOverlayPauseRequest(true, console), PauseRequest::SuspendSimulation);

    console.PauseOnOpen = false;
    EXPECT_EQ(DebugOverlayPauseRequest(false, console), PauseRequest::None);
    EXPECT_EQ(DebugOverlayPauseRequest(true, console), PauseRequest::InputOnly);
}

TEST_F(PauseStateTest, AHoldStandsWhateverTheSourcesSay)
{
    PauseHoldLease held = Pause.Hold(PauseRequest::SuspendSimulation);
    Pause.Apply(Runtime, &Contexts);
    EXPECT_TRUE(Runtime.IsSimulationSuspended());

    AskFor(PauseSource::Shell, PauseRequest::SuspendSimulation);
    AskFor(PauseSource::Shell, PauseRequest::None);
    EXPECT_TRUE(Runtime.IsSimulationSuspended()) << "the pause menu resuming lifted a hold it does not own";
    EXPECT_TRUE(Contexts.IsSuspended());

    held.Reset();
    Pause.Apply(Runtime, &Contexts);
    EXPECT_FALSE(Runtime.IsSimulationSuspended());
    EXPECT_FALSE(Contexts.IsSuspended());
}

TEST_F(PauseStateTest, OneHoldGoingLeavesAnotherStanding)
{
    PauseHoldLease first = Pause.Hold(PauseRequest::SuspendSimulation);
    PauseHoldLease second = Pause.Hold(PauseRequest::InputOnly);
    EXPECT_EQ(Pause.HoldCount(), 2u);

    first.Reset();
    Pause.Apply(Runtime, &Contexts);
    EXPECT_TRUE(Pause.IsPaused());
    EXPECT_FALSE(Runtime.IsSimulationSuspended()) << "the input-only hold stopped the world";

    PauseHoldLease third = Pause.Hold(PauseRequest::SuspendSimulation);
    EXPECT_EQ(Pause.HoldCount(), 2u) << "a released slot was not reused";
    second.Reset();
    third.Reset();
    EXPECT_EQ(Pause.HoldCount(), 0u);
    EXPECT_FALSE(Pause.IsPaused());
}

TEST_F(PauseStateTest, AHoldInALiveSessionOnlyQuietsInput)
{
    PauseHoldLease held = Pause.Hold(PauseRequest::SuspendSimulation);
    SetSessionLive(true);
    EXPECT_TRUE(Contexts.IsSuspended());
    EXPECT_FALSE(Runtime.IsSimulationSuspended()) << "a hold froze a world other machines share";
}

TEST_F(PauseStateTest, HoldingNothingIsNoHold)
{
    const PauseHoldLease none = Pause.Hold(PauseRequest::None);
    EXPECT_FALSE(none.IsValid());
    EXPECT_FALSE(Pause.IsPaused());
}
