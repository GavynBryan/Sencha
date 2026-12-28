#include "ShippedUiContent.h"
#include "UiPackageDirectory.h"

#include <authored/AuthoredApi.h>
#include <gtest/gtest.h>

#include <app/BackRouter.h>
#include <app/EngineVocabulary.h>
#include <app/PauseMenu.h>
#include <app/PauseState.h>
#include <app/ShellVerbs.h>
#include <assets/data/DataAssetCache.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/VerbBindingData.h>
#include <authored/VerbBindingSet.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/assets/AssetLease.h>
#include <ecs/World.h>
#include <sencha/testing/UiPointerEvents.h>
#include <ui/UiService.h>

#include <SDL3/SDL.h>

#include <memory>
#include <string>
#include <vector>

// The stock menu's behaviour coming from binding data.
//
// What Resume and Quit do is a record in the engine's own shell.bindings asset,
// resolved against the World's catalog like any other content. The things that
// must not regress in the process are the ones that were true before: a native
// handler still overrides an entry, a disabled entry still runs nothing, and a
// click queued before a reorder still means the row the player pressed.

namespace
{
// A root page shaped like the shipped one -- same model, same action, same
// repeated rows -- with a layout this test owns, so a click lands on a known
// row without asserting anything about how the product's chrome is styled.
constexpr std::string_view kMarkup = R"RML(<rml>
<head><link type="text/rcss" href="shell.rcss"/></head>
<body data-model="pause">
    <div id="title">{{title}}</div>
    <div id="entries">
        <div class="entry" data-for="entry : entries"
             data-event-click="pause_activate(it_index)" tab-index="auto">{{entry}}</div>
    </div>
</body>
</rml>)RML";

constexpr float kRowTop = 100.0f;
constexpr float kRowHeight = 40.0f;

constexpr std::string_view kStyle = R"(
body { display: block; width: 100%; height: 100%; pointer-events: none; }
#title { display: block; position: absolute; left: 0px; top: 0px;
         width: 300px; height: 40px; }
#entries { display: block; position: absolute; left: 0px; top: 100px;
           width: 300px; height: 400px; pointer-events: auto; }
.entry { display: block; width: 300px; height: 40px; pointer-events: auto;
         tab-index: auto; }
)";

void ClickRow(UiService& ui, std::size_t row)
{
    UiClickAt(ui, 150.0f, kRowTop + kRowHeight * static_cast<float>(row) + kRowHeight * 0.5f);
}

// Stands in for the host's exit path: the engine's own quit operation needs an
// Engine, and what is being proved here is that the menu reaches an operation
// at all, not what Engine::RequestExit does with it.
class ExitRecorder
{
public:
    VerbAdmission Invoke(const VerbInvocation&)
    {
        ++Requests;
        return VerbAdmission::Accepted;
    }

    int Requests = 0;
};

class ShellVerbHost
{
public:
    ShellVerbHost()
    {
        Packages.Write("shell", kMarkup, kStyle);
        // The test's own document, and the engine's real content beside it so the shipped
        // binding asset is the one under test.
        Content = std::make_unique<ShippedUiContent>(std::vector<std::filesystem::path>{ Packages.PathString() });
        Ui = &Content->Service();
        Surface = Ui->CreateSurface("shell", RenderExtent{ 800, 600 });

        InstallAuthoredVocabulary(Entities);
        Verbs = FindVerbRegistry(Entities);
        EXPECT_TRUE(InstallEngineVocabulary(Entities));

        Menu = std::make_unique<PauseMenu>(*Ui, Surface, Pause, Router);
        Menu->Model().SetRootPage("asset://ui/shell.sui");
        Menu->Model().InstallDefaults("Exit to Desktop");
    }

    ~ShellVerbHost()
    {
        Menu.reset();
        Controller.reset();
    }

    ShellVerbHost(const ShellVerbHost&) = delete;
    ShellVerbHost& operator=(const ShellVerbHost&) = delete;

    // Loads the engine's shipped binding asset and puts the stock entries on it,
    // which is exactly what Engine::Run's composition does.
    [[nodiscard]] bool InstallAuthoredBehaviour()
    {
        RuntimeAssets& assets = Content->Assets();
        const AssetLease lease = assets.Assets.LoadLease(kShellBindingsAsset, AssetType::Data);
        if (!lease.IsValid())
            return false;
        BindingLease = DataAssetCacheHandle(&assets.DataAssets,
                                            DataAssetHandle::FromToken(lease.OpaqueToken()));
        const auto* library = assets.DataAssets.TryGet<VerbBindingLibrary>(
            BindingLease.GetToken(), std::string(kVerbBindingsTypeName));
        if (library == nullptr)
            return false;

        std::vector<std::string> errors;
        Bindings.Instantiate(*library, MakeVerbBindingEnvironment(Entities), errors);
        EXPECT_TRUE(errors.empty()) << (errors.empty() ? std::string{} : errors.front());

        Controller = std::make_unique<VerbDispatcher>(*Verbs);
        Resume = std::make_unique<RuntimeResumeOperation>(*Menu);
        ResumeToken = BindAuthoredApi(Controller.get(), nullptr, *Resume);
        QuitToken = Controller->Bind(Verbs->Find(AuthoredApiDefinition<ApplicationQuitOperation>::Name_Quit), Exit);

        Menu->SetVerbBindings(Controller.get(), &Bindings);
        return Menu->Model().SetBinding(kPauseResume, MakeVerbBindingKey(kShellResumeBinding))
            && Menu->Model().SetBinding(kPauseExit, MakeVerbBindingKey(kShellQuitBinding));
    }

    void Frame()
    {
        Menu->Update();
        Ui->Update();
    }

    UiPackageDirectory Packages;
    std::unique_ptr<ShippedUiContent> Content;
    UiService* Ui = nullptr;
    UiSurfaceId Surface;
    PauseState Pause;
    BackRouter Router;
    std::unique_ptr<PauseMenu> Menu;

    World Entities;
    VerbRegistry* Verbs = nullptr;
    VerbBindingSet Bindings;
    DataAssetCacheHandle BindingLease;
    std::unique_ptr<VerbDispatcher> Controller;
    std::unique_ptr<RuntimeResumeOperation> Resume;
    ExitRecorder Exit;
    AuthoredApiBindings ResumeToken;
    VerbBindingToken QuitToken;
};
}

TEST(ShellVerbBindings, TheShippedAssetResolvesAgainstTheEnginesOwnVocabulary)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour())
        << "the engine ships shell.bindings.sdata and both stock records must resolve";

    const CompiledVerbBinding* resume = host.Bindings.Find(kShellResumeBinding);
    const CompiledVerbBinding* quit = host.Bindings.Find(kShellQuitBinding);
    ASSERT_NE(resume, nullptr);
    ASSERT_NE(quit, nullptr);
    EXPECT_EQ(resume->Verb, host.Verbs->Find(AuthoredApiDefinition<RuntimeResumeOperation>::Name_Resume));
    EXPECT_EQ(quit->Verb, host.Verbs->Find(AuthoredApiDefinition<ApplicationQuitOperation>::Name_Quit));
    // No arguments and no inputs: what resuming does to the world is PauseState's
    // answer, not a caller's choice.
    EXPECT_TRUE(resume->Inputs.empty());
    EXPECT_EQ(resume->Constants.Size(), 0u);
}

TEST(ShellVerbBindings, ResumeThroughTheAuthoredBindingClosesTheShellInTheSameFrame)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour());

    host.Menu->Open();
    host.Frame();
    ASSERT_TRUE(host.Menu->IsOpen());
    ASSERT_TRUE(host.Pause.IsPaused());

    ClickRow(*host.Ui, 0);
    // One frame, no fixed ticks: the resume is admitted during the drain and the
    // pages close after it, which is what stops a handler destroying the model
    // it is being dispatched from.
    host.Frame();

    EXPECT_EQ(host.Menu->LastAuthoredAdmission(), VerbAdmission::Accepted);
    EXPECT_FALSE(host.Menu->IsOpen());
    EXPECT_FALSE(host.Pause.IsPaused());
}

TEST(ShellVerbBindings, TheExitEntryReachesTheHostsOperation)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour());

    host.Menu->Open();
    host.Frame();
    // Resume, then the way out: Options is absent without a page behind it.
    ASSERT_EQ(host.Menu->Model().Entries().size(), 2u);

    ClickRow(*host.Ui, 1);
    host.Frame();

    EXPECT_EQ(host.Exit.Requests, 1);
    EXPECT_EQ(host.Menu->LastAuthoredAdmission(), VerbAdmission::Accepted);
    // Asking to leave is not leaving: the shell stays up, and what happens next
    // is the host's answer.
    EXPECT_TRUE(host.Menu->IsOpen());
}

TEST(ShellVerbBindings, ANativeHandlerReplacesTheAuthoredBehaviourRatherThanRunningBesideIt)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour());

    int native = 0;
    (void)host.Menu->Model().SetHandler(kPauseExit, [&native](PauseMenuContext&) { ++native; });
    EXPECT_FALSE(host.Menu->Model().Binding(kPauseExit).IsValid())
        << "an entry with a native handler kept its authored binding, so it does both";

    host.Menu->Open();
    host.Frame();
    ClickRow(*host.Ui, 1);
    host.Frame();

    EXPECT_EQ(native, 1);
    EXPECT_EQ(host.Exit.Requests, 0);
}

TEST(ShellVerbBindings, AnAuthoredBindingReplacesANativeHandler)
{
    ShellVerbHost host;
    int native = 0;
    (void)host.Menu->Model().SetHandler(kPauseExit, [&native](PauseMenuContext&) { ++native; });
    ASSERT_TRUE(host.InstallAuthoredBehaviour());

    EXPECT_EQ(host.Menu->Model().Handler(kPauseExit), nullptr)
        << "assigning authored behaviour left a native handler that would also run";

    host.Menu->Open();
    host.Frame();
    ClickRow(*host.Ui, 1);
    host.Frame();

    EXPECT_EQ(native, 0);
    EXPECT_EQ(host.Exit.Requests, 1);
}

TEST(ShellVerbBindings, ADisabledEntryRunsNothing)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour());
    ASSERT_TRUE(host.Menu->Model().SetEnabled(kPauseExit, false));

    host.Menu->Open();
    host.Frame();
    ClickRow(*host.Ui, 1);
    host.Frame();

    EXPECT_EQ(host.Exit.Requests, 0);
    EXPECT_TRUE(host.Menu->IsOpen());
}

TEST(ShellVerbBindings, AQueuedClickKeepsTheMeaningTheRowHadWhenItWasPressed)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour());

    host.Menu->Open();
    host.Frame();
    ASSERT_EQ(host.Menu->Model().Entries()[0].Command, kPauseResume);

    // Pressed the second row, which is the way out.
    ClickRow(*host.Ui, 1);

    // The game reorders the menu before the frame that drains it. The player
    // pressed a row in the list they were looking at; nothing about that press
    // says "whatever ends up second".
    ASSERT_TRUE(host.Menu->Model().MoveBefore(kPauseExit, kPauseResume));
    host.Menu->MarkModelChanged();
    host.Frame();

    EXPECT_EQ(host.Exit.Requests, 1);
    // And not the resume that moved into the pressed row's position.
    EXPECT_TRUE(host.Menu->IsOpen());
    EXPECT_TRUE(host.Pause.IsPaused());
}

TEST(ShellVerbBindings, AHostThatComposedNoVocabularyReportsTheEntryUnavailable)
{
    // A tool, a dedicated server, a build with no engine content: the entry
    // still exists and still presents, and pressing it reaches nothing rather
    // than reaching through a null owner.
    ShellVerbHost host;
    ASSERT_TRUE(host.Menu->Model().SetBinding(kPauseResume,
                                              MakeVerbBindingKey(kShellResumeBinding)));

    host.Menu->Open();
    host.Frame();
    ClickRow(*host.Ui, 0);
    host.Frame();

    EXPECT_EQ(host.Menu->LastAuthoredAdmission(), VerbAdmission::Unavailable);
    EXPECT_TRUE(host.Menu->IsOpen());
    EXPECT_TRUE(host.Pause.IsPaused());
}

TEST(ShellVerbBindings, AuthoredResumeClosesAMenuThatNeverStoppedALiveSession)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour());
    host.Pause.SetSessionLive(true);

    host.Menu->Open();
    host.Frame();
    EXPECT_TRUE(host.Pause.IsPaused());
    EXPECT_FALSE(host.Pause.SuspendsSimulation());

    ClickRow(*host.Ui, 0);
    host.Frame();

    EXPECT_FALSE(host.Menu->IsOpen());
    EXPECT_FALSE(host.Pause.IsPaused());
}

TEST(ShellVerbBindings, ResumingWithNothingOpenIsRefusedRatherThanSilentlyAccepted)
{
    ShellVerbHost host;
    ASSERT_TRUE(host.InstallAuthoredBehaviour());

    const CompiledVerbBinding* resume = host.Bindings.Find(kShellResumeBinding);
    ASSERT_NE(resume, nullptr);
    EXPECT_EQ(host.Controller->Invoke(*resume, {}).Status, VerbAdmission::Refused);
}
