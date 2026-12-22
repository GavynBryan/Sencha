#pragma once

#include <app/BackRouter.h>
#include <app/PauseMenuModel.h>
#include <app/PauseState.h>
#include <authored/VerbBindingSet.h>
#include <authored/VerbDispatcher.h>
#include <ecs/EntityId.h>
#include <input/InputActionState.h>
#include <ui/UiAction.h>
#include <ui/UiScreenDesc.h>
#include <ui/UiScreenHandle.h>
#include <ui/UiSurface.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

class UiService;

//=============================================================================
// PauseMenu
//
// The application shell's pages: which one is on top, what Back means there,
// and what the entries do.
//
// Owns its own stack, because the UI layer deliberately owns none --
// UiService::Navigate sends a key into a document and nothing more, and a modal
// flag traps focus. Routing is this layer's, and it is a vector rather than a
// router: pushing a page, popping one, and resuming when the last goes is the
// whole of it.
//
// Touches no SDL, no timescale and no input context. It asks PauseState for a
// pause while a page is open; what that does to the world is PauseState's answer.
//=============================================================================
class PauseMenu
{
public:
    PauseMenu(UiService& ui, UiSurfaceId surface, PauseState& pause, BackRouter& router);
    ~PauseMenu();

    PauseMenu(const PauseMenu&) = delete;
    PauseMenu& operator=(const PauseMenu&) = delete;
    PauseMenu(PauseMenu&&) = delete;
    PauseMenu& operator=(PauseMenu&&) = delete;

    [[nodiscard]] PauseMenuModel& Model() { return Model_; }
    [[nodiscard]] const PauseMenuModel& Model() const { return Model_; }

    // Opens the root page, pausing as it goes. What a HUD button calls.
    void Open();

    // Closes every page and stops asking for a pause.
    void Close();

    // What an open menu asks for. A game whose world should run on behind its
    // menu sets InputOnly.
    void SetPauseWhileOpen(PauseRequest request);

    [[nodiscard]] bool IsOpen() const { return !Pages.empty(); }
    [[nodiscard]] std::size_t Depth() const { return Pages.size(); }

    // A page on top of the current one: an options screen, a confirmation. It owns what it shows
    // and what its actions mean. No two open pages may share a model name.
    struct Page
    {
        UiScreenDesc Desc;
        // Fills the screen in: as it opens, when the page over it goes, after each of its
        // actions, and in any frame IsStale answers true.
        std::function<void(UiScreenHandle)> Publish;
        // May be null, for a page nothing but its own actions changes.
        std::function<bool()> IsStale;
        std::function<void(const UiAction&)> OnAction;
        // Called once as the page goes, however it goes. A page that changed something
        // durable commits it here rather than on every keystroke.
        std::function<void()> Closed;
    };

    // Over an open page, one whose screen does not open is not kept, nor its Closed called.
    void Push(Page page);

    // Drops the top page. Resuming when the last one goes is Back's job, not
    // this one's, so a handler can replace a page without leaving the shell.
    void Pop();

    // What the Resume entry calls. Deferred to the end of the frame's update
    // rather than acted on immediately: closing the page a handler is running
    // inside would destroy the model it was dispatched from.
    void RequestResume() { ResumeRequested = true; }

    // Has the next update fill the top page in again. A game that changes an entry or an
    // option while its page is open calls this.
    void MarkModelChanged() { PublishDue = true; }

    // Where an entry's authored binding is resolved and what invokes it.
    //
    // Both null in a host that composed no vocabulary -- a tool, a test, a
    // dedicated server -- which is what makes an entry with an authored binding
    // report itself unavailable rather than reach through a null owner. Set
    // once during startup composition, before the menu can be opened.
    void SetVerbBindings(VerbDispatcher* dispatcher, const VerbBindingSet* bindings)
    {
        Verbs = dispatcher;
        VerbBindings = bindings;
    }

    // Who an authored entry acts for: the participant at this machine. Set by
    // the host as that changes; invalid means nobody, which an operation that
    // needs an instigator refuses.
    void SetInstigator(EntityId participant) { Instigator = participant; }

    // What the last drained activation resolved to, for a headless test and for
    // a diagnostic surface. Absent when the entry ran a native handler.
    [[nodiscard]] VerbAdmission LastAuthoredAdmission() const { return LastAdmission; }

    // Moves focus on the top page, or activates what has focus, for each of the
    // shell's Accept and direction actions fired this frame. Those resolve only
    // while the shell owns input, so outside a menu the keys stay the game's.
    // Once a frame, before Update.
    void Navigate(const InputActionView& actions);

    // Once a frame, before the UI service's own update, so that what a page
    // asked for this frame shows in it.
    void Update();

    // The page stack's answer to Back. Registered with the router twice: as the
    // fallback that opens the shell from gameplay, and -- while pages are open
    // -- above game UI, so an inventory left open behind a menu cannot take the
    // player's Resume press.
    bool Back();

private:
    struct OpenPage
    {
        Page Content;
        UiScreenHandle Screen;
    };

    [[nodiscard]] Page MakeRootPage();
    void PublishRoot(UiScreenHandle screen);
    void OnRootAction(const UiAction& action);

    void CloseTop();
    void RunActionsOnTop();
    void PublishTopIfDue();
    void Dispatch(PauseCommandId command);

    UiService& Ui;
    UiSurfaceId Surface;
    PauseState& Pause;
    PauseRequest PauseWhileOpen = PauseRequest::SuspendSimulation;
    BackRouter& Router;
    PauseMenuModel Model_;

    std::vector<OpenPage> Pages;

    // The row-to-command relation the document is currently repeating over,
    // captured when the labels were published.
    //
    // A click is drained against what the player was looking at, not against
    // what the model says now: a game that reordered the menu between the
    // publish and the drain would otherwise make a queued press mean whichever
    // command moved into that row.
    std::vector<PauseCommandId> PublishedCommands;

    VerbDispatcher* Verbs = nullptr;
    const VerbBindingSet* VerbBindings = nullptr;
    EntityId Instigator;
    VerbAdmission LastAdmission = VerbAdmission::Unavailable;

    // Held for the shell's lifetime: with nothing open, Back opens the menu.
    BackConsumerLease Fallback;
    // Held only while a page is open, in the band above game UI.
    BackConsumerLease Shell;

    // Set by a handler that asked to resume, applied once the dispatch that
    // asked has finished -- popping the page a handler is running inside would
    // destroy the model it was dispatched from.
    bool ResumeRequested = false;
    bool PublishDue = false;
};
