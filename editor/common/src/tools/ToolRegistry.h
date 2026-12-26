#pragma once

#include "ITool.h"

#include "input/InputEvent.h"

#include <math/Vec.h>

#include <functional>
#include <memory>
#include <string_view>
#include <vector>

struct EditorViewport;
struct ToolContext;

class ActiveResources;

class ToolRegistry
{
public:
    explicit ToolRegistry(ToolContext& context);

    void Register(std::unique_ptr<ITool> tool);
    bool Activate(std::string_view id);
    bool Activate(std::size_t index);
    // Puts a tool's variant in effect for the work that follows. A tool that
    // is not the active one is entered first, as Activate enters it; the
    // active tool instead resolves what it has staged the way a save does
    // (CommitPending), so a choice made mid-work places that work rather than
    // reshaping it. Then the variant is selected on the tool.
    bool SelectVariant(std::size_t index, std::size_t variant);

    // Puts a tool nobody can choose in hand, for one errand: it is not in
    // GetTools, and it goes when it is put back or another tool is activated.
    // The lender outlives the registry.
    void Borrow(ITool& tool);
    // The tool the borrowed one interrupted is in hand again.
    void PutBack();

    [[nodiscard]] ITool* GetActiveTool();
    [[nodiscard]] const ITool* GetActiveTool() const;
    // -1 while a borrowed tool is in hand, which is none of GetTools.
    [[nodiscard]] int GetActiveIndex() const;
    [[nodiscard]] const std::vector<std::unique_ptr<ITool>>& GetTools() const;

    // The shared context, for UI that drives tool operations directly (e.g. the
    // Tool Properties panel regenerating a tool's pending preview).
    [[nodiscard]] ToolContext& GetContext() { return *Context; }
    [[nodiscard]] const ToolContext& GetContext() const { return *Context; }

    // Points the registry at a new context. The tools outlive any one document,
    // so a document swap rebinds them here instead of rebuilding them, which is
    // what lets a tool hold settings and stay active across the swap. The caller
    // resolves in-flight tool state before rebinding; nothing here does.
    void Rebind(ToolContext& context) { Context = &context; }

    // Tells the tool in hand when a held resource changes, against whichever
    // context the registry is bound to at the time.
    void ForwardResourceChanges(ActiveResources& resources);

    // Aborts the active tool's in-progress gesture, if any. (W4.)
    void Cancel();

    InputConsumed Click(EditorViewport& viewport, const PointerEvent& pointer);
    InputConsumed DoubleClick(EditorViewport& viewport, const PointerEvent& pointer);
    std::unique_ptr<IInteraction> BeginDrag(EditorViewport& viewport, const PointerEvent& pressPointer);
    std::unique_ptr<IInteraction> TakeHandedGesture();
    InputConsumed Hover(EditorViewport& viewport, Vec2d pos);
    void HoverEnd();
    InputConsumed OnInput(const InputEvent& event);

private:
    // The tool in hand put down, with whatever drag it had begun.
    void LetGo();

    ToolContext* Context;
    std::vector<std::unique_ptr<ITool>> Tools;
    // -1 until something activates. Registration alone never activates: a tool
    // that was never entered through Activate has not had OnActivate run, and
    // treating it as current would skip that setup.
    int ActiveIndex = -1;
    ITool* Borrowed = nullptr;
    std::shared_ptr<std::function<void(AssetType)>> ResourceWatch;
};
