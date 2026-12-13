#include "SelectTool.h"

#include <SDL3/SDL_keycode.h>


#include "document/interactions/MarqueeInteraction.h"
#include "document/EditorScene.h"
#include "commands/CommandStack.h"
#include "meshedit/LoopSelection.h"
#include "meshedit/MeshEditService.h"
#include "meshedit/MeshElementKindTraits.h"
#include "meshedit/MeshElements.h"
#include "meshedit/PathSelection.h"
#include "selection/SelectionFold.h"
#include "selection/SelectionService.h"
#include "selection/commands/SelectCommand.h"
#include "tools/ToolContext.h"
#include "viewport/EditorViewport.h"
#include "viewport/MarqueeState.h"
#include "viewport/Picking.h"

#include <array>
#include <memory>
#include <vector>

namespace
{
// The icon for each element mode: a presentation fact, kept beside the tool
// that shows the modes rather than in the layer-agnostic traits.
constexpr std::array<IconId, MeshElementKindCount> kModeIcons = {
    IconId::ModeObject,
    IconId::ModeVertex,
    IconId::ModeEdge,
    IconId::ModeFace,
};

// Expand the loop through the element under the cursor (edge loop or face strip),
// restricted to the active body. Empty if nothing resolves.
std::vector<SelectableRef> GatherLoop(ToolContext& ctx, EditorViewport& viewport, Vec2d pos,
                                      MeshElementKind mode, EntityId restrictTo)
{
    const SelectableRef seed = ctx.Picking.PickLoopSeedEdge(viewport, pos, ctx.Scene, mode, restrictTo);
    const BrushMesh* mesh = seed.IsValid() ? ctx.Scene.TryGetBrushMesh(seed.Entity) : nullptr;
    const Transform3f* transform = seed.IsValid() ? ctx.Scene.TryGetWorldTransform(seed.Entity) : nullptr;
    if (mesh == nullptr || transform == nullptr)
        return {};
    return GatherLoopSelection(*mesh, *transform, seed, mode);
}

// Every face or vertex of one brush (for double-click-selects-the-whole-mesh).
std::vector<SelectableRef> AllElementsOf(const EditorScene& scene, EntityId entity, MeshElementKind mode)
{
    const BrushMesh* mesh = scene.TryGetBrushMesh(entity);
    const Transform3f* transform = scene.TryGetWorldTransform(entity);
    if (mesh == nullptr || transform == nullptr)
        return {};
    return MeshElements::AllRefs(*mesh, *transform, scene.GetRegistry().Id, entity, mode);
}
}

SelectTool::SelectTool()
{
    const auto& kinds = AllMeshElementKinds();
    for (std::size_t i = 0; i < kinds.size(); ++i)
        Variants[i] = { .Label = Traits(kinds[i]).Label, .Icon = kModeIcons[static_cast<std::size_t>(kinds[i])] };
}

int SelectTool::GetActiveVariant(const ToolContext& ctx) const
{
    const auto& kinds = AllMeshElementKinds();
    const MeshElementKind kind = ctx.MeshEdit.GetElementKind();
    for (std::size_t i = 0; i < kinds.size(); ++i)
        if (kinds[i] == kind)
            return static_cast<int>(i);
    return -1;
}

void SelectTool::SelectVariant(ToolContext& ctx, std::size_t index)
{
    const auto& kinds = AllMeshElementKinds();
    if (index < kinds.size())
        ctx.MeshEdit.SetElementKind(kinds[index]);
}

std::string_view SelectTool::GetId() const
{
    return "select";
}

std::string_view SelectTool::GetDisplayName() const
{
    return "Select";
}

IconId SelectTool::GetIcon() const
{
    return IconId::Pointer;
}

// Unmodified letters here stay clear of the fly camera's W/A/S/D and Q/E.
ITool::Shortcut SelectTool::GetShortcut() const { return { SDLK_V, {} }; }

InputConsumed SelectTool::OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    const MeshElementKind mode = ctx.MeshEdit.GetElementKind();
    const bool plainClick = !pointer.Modifiers.Shift && !pointer.Modifiers.Ctrl;
    const bool altLoop = pointer.Modifiers.Alt
        && (mode == MeshElementKind::Edge || mode == MeshElementKind::Face);

    // Pick any brush, even in an element mode: a click on another mesh's element
    // selects it and switches the active body. (Was locked to the primary's brush.)
    const SelectionSnapshot current = ctx.Selection.GetSnapshot();
    const bool elementMode = mode != MeshElementKind::Object;

    // Plain pick (skipped for an explicit Alt-loop, which seeds from an edge).
    SelectableRef picked;
    if (!altLoop)
        picked = ctx.Picking.Pick(viewport, pointer.Position, ctx.Scene,
                                  EditModePickRequest(mode, current.Primary));

    // Re-clicking the already-primary edge/face completes its loop (the "click the
    // last highlighted element again" gesture), like Alt-click or a double-click.
    const bool reclickLoop = plainClick && picked.IsValid() && picked == current.Primary
        && (mode == MeshElementKind::Edge || mode == MeshElementKind::Face);

    // A loop stays within the brush under the cursor: the picked element's, or the
    // Alt-loop seed's (left empty so PickLoopSeedEdge finds it on any brush).
    std::vector<SelectableRef> gathered;
    if (altLoop || reclickLoop)
        gathered = GatherLoop(ctx, viewport, pointer.Position, mode, picked.IsValid() ? picked.Entity : EntityId{});
    else if (picked.IsValid())
        gathered.push_back(picked);

    // Ctrl+click extends along the shortest topological path from the primary to
    // the picked element. Falls back to the plain modifier decode (toggle) when
    // no same-kind primary exists on the same brush.
    bool pathSelect = false;
    if (elementMode && pointer.Modifiers.Ctrl && !pointer.Modifiers.Shift && !altLoop && !reclickLoop
        && picked.IsMeshElement() && current.Primary.IsMeshElement()
        && current.Primary.Kind == picked.Kind && current.Primary.Entity == picked.Entity
        && current.Primary != picked)
    {
        const BrushMesh* mesh = ctx.Scene.TryGetBrushMesh(picked.Entity);
        if (mesh != nullptr)
        {
            std::vector<SelectableRef> path = GatherPathSelection(*mesh, current.Primary, picked);
            if (!path.empty())
            {
                gathered = std::move(path);
                pathSelect = true;
            }
        }
    }

    // A void click clears (in element mode too); shift/ctrl void clicks fold an
    // empty gather and leave the selection alone.
    const SelectionFold::Op op = pathSelect
        ? SelectionFold::Op::Add
        : (altLoop || reclickLoop)
            ? SelectionFold::OpForBulk(pointer.Modifiers.Ctrl, pointer.Modifiers.Shift)
            : SelectionFold::OpForClick(pointer.Modifiers.Ctrl, pointer.Modifiers.Shift);
    SelectionSnapshot snapshot = SelectionFold::Apply(current, gathered, op);
    ctx.Commands.Execute(std::make_unique<SelectCommand>(ctx.Selection, std::move(snapshot)));
    return InputConsumed::Yes;
}

InputConsumed SelectTool::OnDoubleClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    const MeshElementKind mode = ctx.MeshEdit.GetElementKind();
    if (mode == MeshElementKind::Object)
        return OnClick(ctx, viewport, pointer);

    const SelectionSnapshot current = ctx.Selection.GetSnapshot();

    std::vector<SelectableRef> gathered;
    if (mode == MeshElementKind::Edge)
    {
        gathered = GatherLoop(ctx, viewport, pointer.Position, mode, EntityId{}); // any brush
    }
    else // Face or Vertex
    {
        const SelectableRef picked = ctx.Picking.Pick(viewport, pointer.Position, ctx.Scene,
                                                      EditModePickRequest(mode, current.Primary));
        if (picked.IsValid())
        {
            // A face already selected double-clicks to its loop (the "two consecutive
            // then the last again" gesture); a fresh face, or any vertex, selects the
            // whole mesh.
            if (mode == MeshElementKind::Face && ctx.Selection.Contains(picked))
                gathered = GatherLoop(ctx, viewport, pointer.Position, mode, picked.Entity);
            else
                gathered = AllElementsOf(ctx.Scene, picked.Entity, mode);
        }
    }

    if (gathered.empty())
        return InputConsumed::Yes;

    SelectionSnapshot snapshot = SelectionFold::Apply(
        current, gathered, SelectionFold::OpForBulk(pointer.Modifiers.Ctrl, pointer.Modifiers.Shift));
    ctx.Commands.Execute(std::make_unique<SelectCommand>(ctx.Selection, std::move(snapshot)));
    return InputConsumed::Yes;
}

std::unique_ptr<IInteraction> SelectTool::BeginDrag(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pressPointer)
{
    // Drag = rubber-band marquee from the press point. The overlay state is shared
    // (ViewportPanel draws it); the interaction resolves the box pick on release.
    ctx.Marquee = MarqueeState{
        .Active = true,
        .Start = pressPointer.Position,
        .Current = pressPointer.Position,
        .Viewport = viewport.Id,
    };
    return std::make_unique<MarqueeInteraction>(pressPointer.Modifiers);
}
