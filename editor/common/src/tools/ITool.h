#pragma once

#include <core/assets/AssetRef.h>

#include "CommandChoice.h"
#include "properties/PropertySource.h"
#include "resources/ActiveResources.h"
#include "tools/ToolDraft.h"
#include "icons/IconId.h"
#include "input/InputEvent.h"
#include "interaction/IInteraction.h"

#include <math/Vec.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <memory>
#include <span>
#include <string_view>

struct EditorViewport;
struct ToolContext;

// What can be dragged on the selection while a tool is in hand.
enum class ToolGizmo : std::uint8_t
{
    Transform,        // the gizmo of the transform mode there is
    ComponentHandles, // only those a component puts on its entity
    None,
};

struct ITool
{
    virtual std::string_view GetId() const = 0;
    virtual std::string_view GetDisplayName() const = 0;

    // The icon the sidebar shows for this tool. None -> the display name text.
    virtual IconId GetIcon() const { return IconId::None; }

    virtual void OnActivate(ToolContext& /*ctx*/) {}
    virtual void OnDeactivate(ToolContext& /*ctx*/) {}

    // Abort any in-progress gesture (e.g. a rubber-band drag) and drop its
    // transient state. Called on Escape and focus loss so a tool gesture can never
    // be left dangling. (W4.)
    virtual void OnCancel(ToolContext& /*ctx*/) {}
    // What the person is holding changed while this tool is in hand: a pending
    // preview built with the old resource takes the new one.
    virtual void OnResourceChanged(ToolContext& /*ctx*/, AssetType /*type*/) {}

    // Resolve any staged-but-uncommitted state, because the document is about to
    // be persisted and a preview must not reach the file unresolved. A tool that
    // stages placed, user-intended geometry commits it; one whose preview is
    // merely a hover artifact reverts. Tools with nothing staged do nothing.
    virtual void CommitPending(ToolContext& /*ctx*/) {}

    // Semantic pointer gestures from the GestureRecognizer (the click-vs-drag
    // deadzone + double-click timing live there, not per tool). A click is a press
    // and release under the deadzone. BeginDrag fires when a press crosses it and
    // returns the interaction that runs the drag — null if this tool doesn't drag.
    virtual InputConsumed OnClick(ToolContext& /*ctx*/, EditorViewport& /*viewport*/, const PointerEvent& /*pointer*/) { return InputConsumed::No; }
    virtual InputConsumed OnDoubleClick(ToolContext& /*ctx*/, EditorViewport& /*viewport*/, const PointerEvent& /*pointer*/) { return InputConsumed::No; }
    virtual std::unique_ptr<IInteraction> BeginDrag(ToolContext& /*ctx*/, EditorViewport& /*viewport*/, const PointerEvent& /*pressPointer*/) { return nullptr; }
    // A press that began outside the views (a file carried off the shelf),
    // arriving held: the interaction that runs the rest of it from view to
    // view, release included. Null if this tool takes none.
    virtual std::unique_ptr<IInteraction> TakeHandedGesture(ToolContext& /*ctx*/) { return nullptr; }
    virtual InputConsumed OnKeyDown(ToolContext& /*ctx*/, const KeyDownEvent& /*event*/) { return InputConsumed::No; }

    // Cursor motion with no button held. A tool that drives a live hover preview
    // (e.g. the edge cut) handles it and returns Yes, which suppresses the default
    // element-hover glow. OnHoverEnd fires when the cursor leaves the viewport, a
    // drag starts, or the tool deactivates, so the tool can drop its preview.
    virtual InputConsumed OnHover(ToolContext& /*ctx*/, EditorViewport& /*viewport*/, Vec2d /*pos*/) { return InputConsumed::No; }
    virtual void OnHoverEnd(ToolContext& /*ctx*/) {}

    // A tool whose whole job is its own interaction (a cut, a carve, a clip) says none; the session
    // honours it, and nothing else learns which tool it was.
    [[nodiscard]] virtual ToolGizmo Gizmo() const { return ToolGizmo::Transform; }

    // What the tool can be set to -- a primitive, a mode, a count -- as
    // properties a surface presents however it likes, and setting one by key
    // from the text that surface read back. The tool answers only in terms of
    // its own settings; it never learns what showed them.
    [[nodiscard]] virtual std::vector<PropertyNode> Parameters(const ToolContext& /*ctx*/) const { return {}; }
    virtual PropertyEditResult SetParameter(ToolContext& /*ctx*/, std::string_view /*key*/, std::string_view /*value*/)
    {
        return PropertyEditResult::Gone;
    }
    // Whether the tool has drafted work waiting on Apply (CommitPending) or
    // Cancel (OnCancel).
    [[nodiscard]] virtual ToolDraft Draft() const { return ToolDraft::None; }
    // One line on what to do next, or why the draft cannot apply; empty for
    // nothing to say.
    [[nodiscard]] virtual std::string Hint(const ToolContext& /*ctx*/) const { return {}; }
    // What the tool consumes, the primary role first: a shell shows the
    // primary one where what is held belongs. Empty when it consumes nothing
    // of its own.
    [[nodiscard]] virtual std::span<const ResourceRole> Resources() const { return {}; }

    // A sub-mode the tool exposes as a choice: what a control shows for it.
    // The tool maps an index back to whatever the choice means, so a surface
    // that lists variants (a radial menu, a properties row) never learns the
    // type behind them, and a tool without any answers with an empty span.
    using Variant = CommandChoice;
    [[nodiscard]] virtual std::span<const Variant> GetVariants() const { return {}; }
    // Index into GetVariants() of the one in effect, or -1.
    [[nodiscard]] virtual int GetActiveVariant(const ToolContext& /*ctx*/) const { return -1; }
    // Puts variant `index` into effect for the work that follows, through
    // whatever owns that state. Callable whether or not the tool is active;
    // the registry resolves anything the tool has staged (CommitPending)
    // before calling it, so this never meets a preview to reshape.
    virtual void SelectVariant(ToolContext& /*ctx*/, std::size_t /*index*/) {}

    // The key that activates this tool. Unmodified letters by convention; the
    // binding is registered under "tool.<id>" and a keymap file can override it.
    // Leave defaulted for a tool reachable only from the sidebar.
    struct Shortcut
    {
        SDL_Keycode   Key = SDLK_UNKNOWN;
        ModifierFlags Mods{};
    };
    [[nodiscard]] virtual Shortcut GetShortcut() const { return {}; }

    virtual ~ITool() = default;
};
