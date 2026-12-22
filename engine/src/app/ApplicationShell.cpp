#include <app/Engine.h>

// The application shell: how the engine puts together the pause menu and options page every
// game starts with. Docs: docs/gameplay/pause.md and docs/gameplay/options.md.

#ifdef SENCHA_ENABLE_UI

#include <app/EngineConsoleBuiltins.h>
#include <app/OptionsScreen.h>
#include <app/PauseMenu.h>
#include <app/ShellVerbs.h>
#include <assets/runtime/RuntimeAssets.h>
#include <audio/AudioService.h>
#include <core/console/ConsoleService.h>
#include <core/console/CVarArchive.h>
#include <ui/UiService.h>

#include <utility>
#include <vector>

namespace
{
    std::vector<OptionRow> BusVolumeRows(const AudioService& audio)
    {
        std::vector<OptionRow> rows;
        for (const BusSlider& slider : audio.BusSliders())
            rows.push_back({ .Label = slider.Label, .CVar = EngineConsoleBuiltins::BusVolumeCVar(slider) });
        return rows;
    }
}

void Engine::ComposeApplicationShell()
{
    // One surface for every page, so that a new page takes the focus from the one under it.
    ShellSurface = UiState->CreateWindowSurface("shell", kUiStackOrderShell);
    // Its keys arrive as the shell's actions (PauseMenu::Navigate); raw keys as well would act twice.
    UiState->SetSurfaceInputPolicy(ShellSurface, UiSurfaceInputPolicy::Pointer);
    PauseMenuState = std::make_unique<PauseMenu>(*UiState, ShellSurface, PauseStateInstance, BackRouterInstance);

    RefreshOptionsCatalog();
    OptionsState.RegisterRows(kEngineOwner, "audio", BusVolumeRows(*AudioState), "audio.volume");

    PauseMenuModel& menu = PauseMenuState->Model();
    menu.InstallDefaults("Exit to Desktop");
    menu.SetOptionsPage("asset://ui/options.rml");
    (void)menu.SetOfferedWhile(kPauseOptions, [this] { return OptionsState.OffersAny(Console().Registry()); });
    (void)menu.SetHandler(kPauseOptions, [this](PauseMenuContext&) { OpenOptions(); });
    InstallStockEntryBehaviour();
}

void Engine::InstallStockEntryBehaviour()
{
    ResumeOperation = std::make_unique<RuntimeResumeOperation>(*PauseMenuState);
    QuitOperation = std::make_unique<ApplicationQuitOperation>(*this);
    ResumeBinding = BindAuthoredApi(VerbDispatcherState.get(), nullptr, *ResumeOperation);
    QuitBinding = BindAuthoredApi(VerbDispatcherState.get(), nullptr, *QuitOperation);
    PauseMenuState->SetVerbBindings(VerbDispatcherState.get(), &ShellBindingSet);

    PauseMenuModel& menu = PauseMenuState->Model();
    if (InstantiateShellBindings())
    {
        (void)menu.SetBinding(kPauseResume, MakeVerbBindingKey(kShellResumeBinding));
        (void)menu.SetBinding(kPauseExit, MakeVerbBindingKey(kShellQuitBinding));
        return;
    }
    // A host without the engine's content still has to be able to resume and leave.
    (void)menu.SetHandler(kPauseResume, [](PauseMenuContext& ctx) { ctx.Menu.RequestResume(); });
    (void)menu.SetHandler(kPauseExit, [this](PauseMenuContext&) { RequestExit(ExitSource::Menu); });
}

void Engine::RefreshOptionsCatalog()
{
    RuntimeAssets& assets = ContentState->Assets();
    if (const OptionsCatalog* catalog = OptionsCatalogLease.Get(assets.Assets, assets.DataAssets))
        OptionsState.SetCatalog(*catalog);
}

void Engine::OpenOptions(std::string_view section)
{
    if (PauseMenuState == nullptr)
        return;
    RefreshOptionsCatalog();
    PauseMenuState->Open();
    PauseMenuState->Push(MakeOptionsPage(
        {
            .Ui = *UiState,
            .Options = OptionsState,
            .Registry = Console().Registry(),
            .SaveSettings =
                [this] {
                    if (SettingsStore != nullptr)
                        (void)SettingsStore->Save(Console().Registry());
                },
        },
        PauseMenuState->Model().OptionsPage(), section));
}

#endif
