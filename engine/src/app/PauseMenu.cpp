#include <app/PauseMenu.h>

#include <authored/VerbBinding.h>
#include <input/InputActionRegistry.h>
#include <input/ShellInputActions.h>
#include <ui/UiAction.h>
#include <ui/UiService.h>

#include <cstdint>
#include <utility>

namespace
{
    // Where each stands in the lists PauseMenuModel::Describe declares.
    const UiModelPropertyId kTitle = UiPropertyIdAt(0);
    const UiModelArrayId kEntries = UiArrayIdAt(0);
}

PauseMenu::PauseMenu(UiService& ui, UiSurfaceId surface, PauseState& pause, BackRouter& router)
    : Ui(ui)
    , Surface(surface)
    , Pause(pause)
    , Router(router)
{
    // Last in the order, permanently: "Back opens the menu" is the absence of
    // anyone else wanting it rather than a claim over them.
    Fallback = Router.AddConsumer("pause_shell", BackPriority::Fallback, [this] {
        if (IsOpen())
            return false;
        Open();
        return true;
    });
}

PauseMenu::~PauseMenu()
{
    // Before the leases go, so a consumer cannot be called against a half-torn
    // menu, and before the UI service outlives screens it still holds.
    while (!Pages.empty())
        CloseTop();
}

PauseMenu::Page PauseMenu::MakeRootPage()
{
    Page root;
    root.Desc = Model_.Describe();
    root.Publish = [this](UiScreenHandle screen) { PublishRoot(screen); };
    root.IsStale = [this] { return Model_.OfferedCommands() != PublishedCommands; };
    root.OnAction = [this](const UiAction& action) { OnRootAction(action); };
    return root;
}

void PauseMenu::PublishRoot(UiScreenHandle screen)
{
    (void)Ui.SetValue(screen, kTitle, UiValue(Model_.Title()));
    (void)Ui.SetArray(screen, kEntries, Model_.Labels());
    PublishedCommands = Model_.OfferedCommands();
}

void PauseMenu::OnRootAction(const UiAction& action)
{
    const auto row = static_cast<std::size_t>(action.Arg(0).AsInt());
    if (row < PublishedCommands.size())
        Dispatch(PublishedCommands[row]);
}

void PauseMenu::CloseTop()
{
    if (Pages.empty())
        return;

    // Before the screen goes, so a page committing something durable is still
    // looking at the state it presented. Moved out first: a handler that
    // reaches back into the stack must not find the entry it is running from.
    if (std::function<void()> closed = std::move(Pages.back().Content.Closed); closed)
        closed();

    if (Pages.back().Screen.IsValid())
        Ui.CloseScreen(Pages.back().Screen);
    Pages.pop_back();

    // The shell's claim on Back lasts exactly as long as a page does.
    if (Pages.empty())
        Shell.Reset();
}

void PauseMenu::Open()
{
    if (IsOpen())
        return;

    Pause.Request(PauseSource::Shell, PauseWhileOpen);

    // Above game UI now that something is open: an inventory left behind the
    // menu must not take the player's Resume press and close itself instead.
    Shell = Router.AddConsumer("pause_pages", BackPriority::Shell, [this] {
        return IsOpen() && Back();
    });

    Push(MakeRootPage());
}

void PauseMenu::Close()
{
    while (!Pages.empty())
        CloseTop();
    Pause.Request(PauseSource::Shell, PauseRequest::None);
}

void PauseMenu::SetPauseWhileOpen(PauseRequest request)
{
    PauseWhileOpen = request;
    if (IsOpen())
        Pause.Request(PauseSource::Shell, request);
}

void PauseMenu::Push(Page page)
{
    const UiScreenHandle screen = Ui.OpenScreen(Surface, page.Desc);
    // Over an open page it would take the player's input and show nothing. The root is kept,
    // because a menu with nothing to show still has to resume.
    if (!screen.IsValid() && IsOpen())
        return;
    Pages.push_back({ std::move(page), screen });

    // Its first content, now rather than next frame: a page that opened empty
    // and filled in a frame later is a page that flickers.
    PublishDue = true;
    PublishTopIfDue();
}

void PauseMenu::Pop()
{
    if (Pages.size() <= 1)
        return;
    CloseTop();
    PublishDue = true;
    PublishTopIfDue();
}

bool PauseMenu::Back()
{
    if (Pages.empty())
    {
        Open();
        return true;
    }
    if (Pages.size() == 1)
    {
        Close();
        return true;
    }
    Pop();
    return true;
}

void PauseMenu::PublishTopIfDue()
{
    if (Pages.empty())
        return;
    const OpenPage& top = Pages.back();
    if (!top.Screen.IsValid() || !top.Content.Publish)
        return;
    if (!PublishDue && !(top.Content.IsStale && top.Content.IsStale()))
        return;
    PublishDue = false;
    top.Content.Publish(top.Screen);
}

void PauseMenu::Dispatch(PauseCommandId command)
{
    if (!command.IsValid() || !Model_.IsEnabled(command))
        return;

    // One behaviour per entry, decided by the model rather than here: an entry
    // with an authored binding has no native handler, and the reverse. Which
    // operation the binding names, and whether it is available, is the
    // dispatcher's answer -- this layer never learns either.
    if (const VerbBindingKey binding = Model_.Binding(command); binding.IsValid())
    {
        LastAdmission = VerbAdmission::Unavailable;
        if (Verbs == nullptr || VerbBindings == nullptr)
            return;
        const CompiledVerbBinding* compiled = VerbBindings->Find(binding);
        if (compiled == nullptr)
        {
            LastAdmission = VerbAdmission::UnresolvedBinding;
            return;
        }
        LastAdmission =
            Verbs->Invoke(*compiled, {}, VerbInvocationSource{ .Parent = {}, .Producer = {}, .Instigator = Instigator, .Tick = 0 }).Status;
        return;
    }

    if (const PauseCommandHandler* handler = Model_.Handler(command); handler != nullptr)
    {
        PauseMenuContext ctx{ *this };
        (*handler)(ctx);
    }
}

void PauseMenu::Navigate(const InputActionView& actions)
{
    if (Pages.empty())
        return;
    static constexpr std::pair<ShellAction, UiNavigation> kMoves[] = {
        { ShellAction::Up, UiNavigation::Up },       { ShellAction::Down, UiNavigation::Down },
        { ShellAction::Left, UiNavigation::Left },   { ShellAction::Right, UiNavigation::Right },
        { ShellAction::Accept, UiNavigation::Accept },
    };
    for (const auto& [action, move] : kMoves)
    {
        if (actions.Fired(InputActionRegistry::IdAt(static_cast<std::size_t>(action))))
            Ui.Navigate(Surface, move);
    }
}

void PauseMenu::RunActionsOnTop()
{
    if (Pages.empty() || !Pages.back().Screen.IsValid())
        return;
    const UiScreenHandle screen = Pages.back().Screen;
    // A copy, because an action may push or pop a page and move the one it came from.
    const std::function<void(const UiAction&)> onAction = Pages.back().Content.OnAction;
    if (!onAction)
        return;
    for (const UiAction& action : Ui.DrainActions(screen))
    {
        onAction(action);
        // What was pressed after the page changed was pressed on a page no longer on top.
        if (Pages.empty() || Pages.back().Screen != screen)
            return;
        PublishDue = true;
    }
}

void PauseMenu::Update()
{
    RunActionsOnTop();

    if (ResumeRequested)
    {
        ResumeRequested = false;
        Close();
    }

    PublishTopIfDue();
}
