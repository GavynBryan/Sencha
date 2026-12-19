#include <gtest/gtest.h>

#include "HeadlessWindow.h"

#include <platform/WindowTextInput.h>

#include <SDL3/SDL.h>

#include <optional>

namespace
{
constexpr SDL_Rect kMenuField{ 10, 20, 100, 30 };
constexpr SDL_Rect kConsoleField{ 50, 400, 1, 13 };

class WindowTextInputTest : public testing::Test
{
protected:
    static bool IsOn(SDL_WindowID window) { return SDL_TextInputActive(SDL_GetWindowFromID(window)); }

    static void ExpectCandidatesAt(SDL_WindowID window, const SDL_Rect& expected)
    {
        SDL_Rect area{};
        ASSERT_TRUE(SDL_GetTextInputArea(SDL_GetWindowFromID(window), &area, nullptr));
        EXPECT_TRUE(SDL_RectsEqual(&area, &expected))
            << "candidates are at " << area.x << ", " << area.y << " " << area.w << "x" << area.h;
    }

    WindowTextInput TextInput;
    HeadlessWindow First;
    HeadlessWindow Second;
    const SDL_WindowID Window = SDL_GetWindowID(First.Handle());
    const SDL_WindowID OtherWindow = SDL_GetWindowID(Second.Handle());
};
} // namespace

TEST_F(WindowTextInputTest, RunsFromTheFirstHoldToTheLastRelease)
{
    TextInput.Hold(Window, TextInputHolder::AuthoredUi, kMenuField);
    EXPECT_TRUE(IsOn(Window));

    TextInput.Hold(Window, TextInputHolder::DebugOverlay, kConsoleField);
    TextInput.Release(Window, TextInputHolder::AuthoredUi);
    EXPECT_TRUE(IsOn(Window)) << "one holder leaving silenced the other's field";

    TextInput.Release(Window, TextInputHolder::DebugOverlay);
    EXPECT_FALSE(IsOn(Window));
}

TEST_F(WindowTextInputTest, CandidatesSitAtTheCaretOfWhoeverAskedLast)
{
    TextInput.Hold(Window, TextInputHolder::AuthoredUi, kMenuField);
    TextInput.Hold(Window, TextInputHolder::DebugOverlay, kConsoleField);
    ExpectCandidatesAt(Window, kConsoleField);

    TextInput.Release(Window, TextInputHolder::DebugOverlay);
    ExpectCandidatesAt(Window, kMenuField);
}

TEST_F(WindowTextInputTest, HoldingAgainMovesTheCaretWithoutASecondHold)
{
    TextInput.Hold(Window, TextInputHolder::DebugOverlay, std::nullopt);
    TextInput.Hold(Window, TextInputHolder::DebugOverlay, kConsoleField);
    ExpectCandidatesAt(Window, kConsoleField);

    TextInput.Release(Window, TextInputHolder::DebugOverlay);
    EXPECT_FALSE(IsOn(Window)) << "a holder that asked twice had to let go twice";
}

TEST_F(WindowTextInputTest, EachWindowIsHeldOnItsOwn)
{
    TextInput.Hold(Window, TextInputHolder::AuthoredUi, kMenuField);
    TextInput.Hold(OtherWindow, TextInputHolder::AuthoredUi, kMenuField);

    TextInput.Release(OtherWindow, TextInputHolder::AuthoredUi);
    EXPECT_FALSE(IsOn(OtherWindow));
    EXPECT_TRUE(IsOn(Window));
}

TEST_F(WindowTextInputTest, AWindowDestroyedWhileHeldLeavesLaterWindowsWorking)
{
    // Enough windows that one is likely to reuse the memory of another.
    for (int opening = 0; opening < 8; ++opening)
    {
        const HeadlessWindow detached;
        const SDL_WindowID id = SDL_GetWindowID(detached.Handle());
        TextInput.Hold(id, TextInputHolder::AuthoredUi, kMenuField);
        EXPECT_TRUE(IsOn(id)) << "window " << opening;
    }
}

TEST_F(WindowTextInputTest, ReleasingWhatWasNeverHeldLeavesTheOtherHoldAlone)
{
    TextInput.Hold(Window, TextInputHolder::AuthoredUi, kMenuField);
    TextInput.Release(Window, TextInputHolder::DebugOverlay);
    EXPECT_TRUE(IsOn(Window));
}

TEST(WindowTextInput, NoWindowIsSafeToHoldAndRelease)
{
    WindowTextInput textInput;
    textInput.Hold(0, TextInputHolder::DebugOverlay, kConsoleField);
    textInput.Release(0, TextInputHolder::DebugOverlay);
}
