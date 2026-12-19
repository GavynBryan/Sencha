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
    static void ExpectCandidatesAt(SDL_Window* window, const SDL_Rect& expected)
    {
        SDL_Rect area{};
        ASSERT_TRUE(SDL_GetTextInputArea(window, &area, nullptr));
        EXPECT_TRUE(SDL_RectsEqual(&area, &expected))
            << "candidates are at " << area.x << ", " << area.y << " " << area.w << "x" << area.h;
    }

    WindowTextInput TextInput;
    HeadlessWindow First;
    HeadlessWindow Second;
    SDL_Window* const Window = First.Handle();
    SDL_Window* const OtherWindow = Second.Handle();
};
} // namespace

TEST_F(WindowTextInputTest, RunsFromTheFirstHoldToTheLastRelease)
{
    TextInput.Hold(Window, TextInputHolder::AuthoredUi, kMenuField);
    EXPECT_TRUE(SDL_TextInputActive(Window));

    TextInput.Hold(Window, TextInputHolder::DebugOverlay, kConsoleField);
    TextInput.Release(Window, TextInputHolder::AuthoredUi);
    EXPECT_TRUE(SDL_TextInputActive(Window)) << "one holder leaving silenced the other's field";

    TextInput.Release(Window, TextInputHolder::DebugOverlay);
    EXPECT_FALSE(SDL_TextInputActive(Window));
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
    EXPECT_FALSE(SDL_TextInputActive(Window)) << "a holder that asked twice had to let go twice";
}

TEST_F(WindowTextInputTest, EachWindowIsHeldOnItsOwn)
{
    TextInput.Hold(Window, TextInputHolder::AuthoredUi, kMenuField);
    TextInput.Hold(OtherWindow, TextInputHolder::AuthoredUi, kMenuField);

    TextInput.Release(OtherWindow, TextInputHolder::AuthoredUi);
    EXPECT_FALSE(SDL_TextInputActive(OtherWindow));
    EXPECT_TRUE(SDL_TextInputActive(Window));
}

TEST_F(WindowTextInputTest, ReleasingWhatWasNeverHeldLeavesTheOtherHoldAlone)
{
    TextInput.Hold(Window, TextInputHolder::AuthoredUi, kMenuField);
    TextInput.Release(Window, TextInputHolder::DebugOverlay);
    EXPECT_TRUE(SDL_TextInputActive(Window));
}

TEST(WindowTextInput, AProcessWithNoWindowHoldsNothing)
{
    WindowTextInput textInput;
    textInput.Hold(nullptr, TextInputHolder::DebugOverlay, kConsoleField);
    textInput.Release(nullptr, TextInputHolder::DebugOverlay);
}
