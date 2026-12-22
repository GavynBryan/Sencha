#include "ShippedUiContent.h"

#include <gtest/gtest.h>

#include <app/BackRouter.h>
#include <app/OptionsScreen.h>
#include <app/PauseMenu.h>
#include <app/PauseState.h>
#include <input/InputActionRegistry.h>
#include <input/ShellInputActions.h>
#include <ui/UiService.h>

#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

// The page stack: what Back means at each depth, and what a page opened over
// the root owns. Driven against the documents the engine actually ships.

namespace
{
class ShellHost
{
public:
    ShellHost()
    {
        const UiSurfaceId surface = Content.Service().CreateSurface("shell", RenderExtent{ 1280, 720 });
        Menu = std::make_unique<PauseMenu>(Content.Service(), surface, Pause, Router);
        Menu->Model().InstallDefaults("Exit to Desktop");
    }

    void Frame()
    {
        Menu->Update();
        Content.Service().Update();
    }

    // Each of `fired` fires, as the shell's actions resolve while it owns input.
    void Queue(std::initializer_list<ShellAction> fired)
    {
        std::vector<InputActionValue> values(static_cast<std::size_t>(ShellAction::Count));
        for (const ShellAction action : fired)
            values[static_cast<std::size_t>(action)].Flags = InputActionFlags::Fired;
        Menu->Navigate(InputActionView{ values });
    }

    void Press(std::initializer_list<ShellAction> fired)
    {
        Queue(fired);
        Frame();
    }

    // A page over the options document, with nothing in it and nothing it does.
    PauseMenu::Page MakePage()
    {
        PauseMenu::Page page;
        page.Desc = DescribeOptionsScreen("asset://ui/options.rml");
        return page;
    }

    // Before the menu, which closes its screens as it goes.
    ShippedUiContent Content;
    PauseState Pause;
    BackRouter Router;
    std::unique_ptr<PauseMenu> Menu;
};
}

TEST(PauseMenuStack, BackFromGameplayOpensTheRootAndPauses)
{
    ShellHost host;
    ASSERT_FALSE(host.Menu->IsOpen());

    EXPECT_TRUE(host.Menu->Back());
    EXPECT_EQ(host.Menu->Depth(), 1u);
    host.Frame();
    EXPECT_TRUE(host.Pause.IsPaused());
}

TEST(PauseMenuStack, BackAtTheRootResumes)
{
    ShellHost host;
    host.Menu->Open();
    host.Frame();
    ASSERT_TRUE(host.Pause.IsPaused());

    EXPECT_TRUE(host.Menu->Back());
    host.Frame();
    EXPECT_FALSE(host.Menu->IsOpen());
    EXPECT_FALSE(host.Pause.IsPaused());
}

TEST(PauseMenuStack, AGameChoosesWhetherItsMenuStopsTheWorld)
{
    ShellHost host;
    host.Menu->Open();
    EXPECT_TRUE(host.Pause.SuspendsSimulation());

    host.Menu->SetPauseWhileOpen(PauseRequest::InputOnly);
    EXPECT_FALSE(host.Pause.SuspendsSimulation());
    EXPECT_TRUE(host.Pause.IsPaused());

    host.Menu->Close();
    host.Menu->SetPauseWhileOpen(PauseRequest::SuspendSimulation);
    EXPECT_FALSE(host.Pause.IsPaused()) << "a closed menu asked for a pause";
}

TEST(PauseMenuStack, BackOnAPushedPagePopsToTheRootWithoutResuming)
{
    // The whole reason the stack exists: Escape in Options goes back to the
    // menu, not out to the game.
    ShellHost host;
    host.Menu->Open();
    host.Frame();
    host.Menu->Push(host.MakePage());
    ASSERT_EQ(host.Menu->Depth(), 2u);

    EXPECT_TRUE(host.Menu->Back());
    EXPECT_EQ(host.Menu->Depth(), 1u);
    host.Frame();
    EXPECT_TRUE(host.Pause.IsPaused()) << "backing out of a page left the game running";
}

TEST(PauseMenuStack, AClosedShellTakesEveryPageWithIt)
{
    ShellHost host;
    host.Menu->Open();
    host.Frame();
    host.Menu->Push(host.MakePage());
    ASSERT_EQ(host.Menu->Depth(), 2u);

    host.Menu->Close();
    host.Frame();
    EXPECT_EQ(host.Menu->Depth(), 0u);
    EXPECT_FALSE(host.Pause.IsPaused());
}

TEST(PauseMenuStack, APageIsFilledInAsItOpensAndAgainOnlyWhenItSaysSo)
{
    ShellHost host;
    int published = 0;
    bool stale = false;
    host.Menu->Open();
    PauseMenu::Page page = host.MakePage();
    page.Publish = [&](UiScreenHandle) { ++published; };
    page.IsStale = [&] { return stale; };
    host.Menu->Push(std::move(page));
    EXPECT_EQ(published, 1);

    host.Frame();
    host.Frame();
    EXPECT_EQ(published, 1) << "an open page nothing changed was filled in again";

    stale = true;
    host.Frame();
    EXPECT_EQ(published, 2);
}

TEST(PauseMenuStack, APageIsFilledInAgainWhenTheOneOverItGoes)
{
    ShellHost host;
    int published = 0;
    host.Menu->Open();
    PauseMenu::Page under = host.MakePage();
    under.Publish = [&](UiScreenHandle) { ++published; };
    host.Menu->Push(std::move(under));
    PauseMenu::Page over = host.MakePage();
    over.Desc.ModelName = "over";
    host.Menu->Push(std::move(over));
    host.Frame();
    ASSERT_EQ(published, 1);

    host.Menu->Back();
    EXPECT_EQ(published, 2);
}

TEST(PauseMenuStack, WhatWasPressedAfterThePageChangedIsDropped)
{
    ShellHost host;
    int exits = 0;
    (void)host.Menu->Model().SetHandler(kPauseResume, [&host](PauseMenuContext& ctx) { ctx.Menu.Push(host.MakePage()); });
    (void)host.Menu->Model().SetHandler(kPauseExit, [&exits](PauseMenuContext&) { ++exits; });
    host.Menu->Open();
    host.Frame();
    host.Press({ ShellAction::Down });

    // Resume, then Exit, both before the menu next runs.
    host.Queue({ ShellAction::Accept });
    host.Queue({ ShellAction::Down });
    host.Queue({ ShellAction::Accept });
    host.Frame();
    EXPECT_EQ(host.Menu->Depth(), 2u);
    host.Menu->Back();
    host.Frame();
    EXPECT_EQ(exits, 0);
}

TEST(PauseMenuStack, APageCommitsOnceAsItCloses)
{
    // The commit boundary a settings store depends on: a value nudged a dozen
    // times is one write when the page goes, not a dozen while it is open.
    ShellHost host;
    int commits = 0;
    host.Menu->Open();
    host.Frame();

    PauseMenu::Page page = host.MakePage();
    page.Closed = [&commits] { ++commits; };
    host.Menu->Push(std::move(page));

    for (int frame = 0; frame < 5; ++frame)
        host.Frame();
    EXPECT_EQ(commits, 0) << "an open page committed while it was still open";

    host.Menu->Back();
    EXPECT_EQ(commits, 1);
    host.Frame();
    EXPECT_EQ(commits, 1) << "closing committed more than once";
}

TEST(PauseMenuStack, ClosingTheShellCommitsThePageUnderneathIt)
{
    // Resume with Options still open: the page has to commit on the way out,
    // or a setting the player just changed is lost to the one path that skips
    // popping it first.
    ShellHost host;
    int commits = 0;
    host.Menu->Open();
    host.Frame();

    PauseMenu::Page page = host.MakePage();
    page.Closed = [&commits] { ++commits; };
    host.Menu->Push(std::move(page));
    host.Frame();

    host.Menu->Close();
    EXPECT_EQ(commits, 1);
}

TEST(PauseMenuStack, APageThatDoesNotOpenIsNotKept)
{
    // Kept, it would take Back and the player's input with nothing on the screen.
    ShellHost host;
    host.Menu->Open();
    host.Menu->Push(host.MakePage());
    ASSERT_EQ(host.Menu->Depth(), 2u);

    host.Menu->Push(host.MakePage());
    EXPECT_EQ(host.Menu->Depth(), 2u) << "a document context holds one model of a name";
    PauseMenu::Page missing = host.MakePage();
    missing.Desc.PackagePath = "asset://ui/no_such_page.rml";
    missing.Desc.ModelName = "missing";
    host.Menu->Push(std::move(missing));
    EXPECT_EQ(host.Menu->Depth(), 2u);
}

TEST(PauseMenuStack, TheShellsDirectionsMoveFocusAndAcceptActivatesIt)
{
    ShellHost host;
    std::vector<std::string> ran;
    (void)host.Menu->Model().SetHandler(kPauseResume, [&ran](PauseMenuContext&) { ran.push_back("resume"); });
    (void)host.Menu->Model().SetHandler(kPauseExit, [&ran](PauseMenuContext&) { ran.push_back("exit"); });
    host.Menu->Open();
    host.Frame();

    host.Press({ ShellAction::Accept });
    EXPECT_TRUE(ran.empty()) << "Accept activated an entry nothing had focused";

    // Down from nothing finds Resume, Down again Exit, and Up comes back to Resume.
    host.Press({ ShellAction::Down });
    host.Press({ ShellAction::Down });
    host.Press({ ShellAction::Up });
    host.Press({ ShellAction::Accept });
    host.Press({ ShellAction::Down });
    host.Press({ ShellAction::Accept });
    EXPECT_EQ(ran, (std::vector<std::string>{ "resume", "exit" }));
}
