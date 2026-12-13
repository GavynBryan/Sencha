#include "BrushTool.h"

#include "properties/SettingProperties.h"




#include "brush/BrushMesh.h"
#include "brush/BrushOps.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityChangeSet.h"
#include "document/interactions/BrushCreateDragInteraction.h"
#include "document/interactions/BrushCreationPlane.h"
#include "resources/ActiveResources.h"
#include "meshedit/MeshEditService.h"
#include "operations/LevelTarget.h"
#include "render/PreviewBuffer.h"
#include "selection/commands/SelectCommand.h"
#include "selection/SelectionService.h"
#include "tools/ToolContext.h"
#include "viewport/GridSettings.h"
#include "viewport/EditorViewport.h"
#include "viewport/Picking.h"
#include "viewport/ViewportProjection.h"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace
{
    // The primitives in the order the controls show them; the two tables are
    // one row per primitive, the kind beside what a control shows for it.
    constexpr std::array<BrushPrimitive, 4> kPrimitiveKinds = {
        BrushPrimitive::Box,
        BrushPrimitive::Plane,
        BrushPrimitive::Cylinder,
        BrushPrimitive::Outline,
    };
    constexpr std::array<ITool::Variant, 4> kPrimitiveVariants = {
        ITool::Variant{ .Label = "Box", .Icon = IconId::Box },
        ITool::Variant{ .Label = "Plane", .Icon = IconId::Plane },
        ITool::Variant{ .Label = "Cylinder", .Icon = IconId::Cylinder },
        ITool::Variant{ .Label = "Outline", .Icon = IconId::Carve },
    };
    static_assert(kPrimitiveKinds.size() == kPrimitiveVariants.size());
    constexpr std::array<std::string_view, 4> kPrimitiveNames = { "Box", "Plane", "Cylinder", "Outline" };
    // How near, in pixels, a click to the first corner closes the outline.
    constexpr float kCloseOutlinePixels = 8.0f;
    constexpr std::array<std::string_view, 2> kFacingNames = { "Outer", "Inner" };

    // The local-space mesh for the pending brush's current settings. Placement
    // lives on the scene entity; this builds shape only.
    BrushMesh BuildPendingMesh(const BrushCreationSettings& settings,
                               const BrushTool::PendingBrush& pending,
                               float depthHalf)
    {
        BrushPrimitiveParams params{};
        params.HalfExtents = pending.HalfExtents;
        params.HalfExtents[pending.DepthAxis] = depthHalf;
        params.DepthAxis = pending.DepthAxis;
        params.CylinderSides = settings.CylinderSides;
        params.PlaneSubdivisions = settings.PlaneSubdivisions;
        params.Outline = pending.Outline;

        BrushMesh mesh = BrushOps::MakePrimitive(settings.ActivePrimitive, params);
        if (settings.Inner)
            mesh = BrushOps::FlipAllFaces(mesh);
        return mesh;
    }

    // World direction of the pending brush's local depth axis under a transform.
    Vec3d PendingDepthDir(const Quatf& rotation, int depthAxis)
    {
        Vec3d local{};
        local[depthAxis] = 1.0f;
        return rotation.RotateVector(local);
    }

    void MeshLocalBounds(const BrushMesh& mesh, Vec3d& outMin, Vec3d& outMax)
    {
        outMin = Vec3d{};
        outMax = Vec3d{};
        if (mesh.Vertices.empty())
            return;
        outMin = mesh.Vertices.front().Position;
        outMax = outMin;
        for (const BrushVertex& vertex : mesh.Vertices)
            for (int a = 0; a < 3; ++a)
            {
                outMin[a] = std::min(outMin[a], vertex.Position[a]);
                outMax[a] = std::max(outMax[a], vertex.Position[a]);
            }
    }

    bool BoundsNearlyEqual(Vec3d aMin, Vec3d aMax, Vec3d bMin, Vec3d bMax)
    {
        constexpr float kBoundsTol = 1e-4f;
        for (int a = 0; a < 3; ++a)
            if (std::abs(aMin[a] - bMin[a]) > kBoundsTol || std::abs(aMax[a] - bMax[a]) > kBoundsTol)
                return false;
        return true;
    }

    void ApplyActiveMaterial(BrushMesh& mesh, const AssetRef& material)
    {
        if (!material.IsValid())
            return;
        for (BrushFace& face : mesh.Faces)
            face.Material.Material = material;
    }
}

BrushTool::BrushTool(LevelTarget& level)
    : Level(level)
{
}

std::string_view BrushTool::GetId() const
{
    return "brush";
}

std::string_view BrushTool::GetDisplayName() const
{
    return "Brush";
}

IconId BrushTool::GetIcon() const
{
    return IconId::Box;
}

void BrushTool::OnActivate(ToolContext& ctx)
{
    // Brush creation works on whole entities. A face/edge/vertex mode left
    // active from the Select tool would keep element picking and gizmo
    // behavior in effect, so drop back to Object.
    if (ctx.MeshEdit.GetElementKind() != MeshElementKind::Object)
    {
        ctx.Selection.ClearMeshElementSelections();
        ctx.MeshEdit.SetElementKind(MeshElementKind::Object);
    }
}

void BrushTool::OnDeactivate(ToolContext& ctx)
{
    // Switching tools is a click-off: the pending brush becomes real. An
    // outline still being drawn is not a brush yet, so it goes.
    ClearOutline(ctx);
    CommitPending(ctx);
}

void BrushTool::OnCancel(ToolContext& ctx)
{
    ClearOutline(ctx);
    CancelPending(ctx);
}

void BrushTool::OnResourceChanged(ToolContext& ctx, AssetType type)
{
    // The uncommitted brush always carries the material in hand.
    if (type == AssetType::Material && HasPending() && PendingMaterialStale(ctx))
        RefreshPending(ctx);
}

InputConsumed BrushTool::OnClick(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pointer)
{
    // Clicking off a pending brush commits it; the click is spent on the commit
    // rather than also changing the selection underneath it.
    if (State == BrushToolState::Pending)
    {
        CommitPending(ctx);
        return InputConsumed::Yes;
    }
    if (Creation.ActivePrimitive == BrushPrimitive::Outline)
        return PlaceCorner(ctx, viewport, pointer.Position);

    const SelectableRef picked = ctx.Picking.Pick(
        viewport, pointer.Position, ctx.Scene, BrushPickRequest{ .Mode = BrushPickMode::EntityOnly });
    if (picked.IsValid() && ctx.Scene.TryGetBrush(picked.Entity) != nullptr)
        ctx.Commands.Execute(std::make_unique<SelectCommand>(ctx.Selection, picked));
    else
        ctx.Commands.Execute(std::make_unique<SelectCommand>(ctx.Selection, SelectableRef{}));
    return InputConsumed::Yes;
}

InputConsumed BrushTool::OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos)
{
    if (Corners.empty() || viewport.Id != CornerView)
        return InputConsumed::No;
    ShowOutline(ctx, ctx.Picking.ProjectPointToPlane(viewport, pos, CornerPlane->Plane));
    return InputConsumed::No;
}

InputConsumed BrushTool::OnKeyDown(ToolContext& ctx, const KeyDownEvent& event)
{
    if (!Corners.empty())
    {
        if (event.Key == SDLK_RETURN || event.Key == SDLK_KP_ENTER)
            CloseOutline(ctx);
        else if (event.Key == SDLK_ESCAPE)
            ClearOutline(ctx);
        else if (event.Key == SDLK_BACKSPACE)
        {
            Corners.pop_back();
            if (Corners.empty())
                ClearOutline(ctx);
            else
                ShowOutline(ctx, std::nullopt);
        }
        else
            return InputConsumed::No;
        return InputConsumed::Yes;
    }
    if (State != BrushToolState::Pending)
        return InputConsumed::No;

    if (event.Key == SDLK_RETURN || event.Key == SDLK_KP_ENTER)
    {
        CommitPending(ctx);
        return InputConsumed::Yes;
    }
    if (event.Key == SDLK_ESCAPE)
    {
        CancelPending(ctx);
        return InputConsumed::Yes;
    }
    return InputConsumed::No;
}

std::unique_ptr<IInteraction> BrushTool::BeginDrag(ToolContext& ctx, EditorViewport& viewport, const PointerEvent& pressPointer)
{
    // Dragging off a pending brush commits it first, then starts the next one.
    CommitPending(ctx);
    // An outline is clicked corner by corner, not dragged.
    if (Creation.ActivePrimitive == BrushPrimitive::Outline)
        return nullptr;

    // Selection is a click; a drag always creates, including inside an existing
    // brush's bounds. The resolver decides the plane and depth (rest on grid,
    // copy a selected brush's off-axis size, or rest on the surface under the
    // cursor in perspective).
    const std::optional<BrushCreationPlane> plane =
        ResolveBrushCreationPlane(ctx, viewport, pressPointer.Position, Creation.ActivePrimitive);
    if (!plane.has_value())
        return nullptr;

    return std::make_unique<BrushCreateDragInteraction>(*plane, *this);
}

void BrushTool::SetPending(ToolContext& ctx, const PendingBrush& pending)
{
    State = BrushToolState::Pending;
    Pending = pending;
    Pending.DepthFloorHalf = ctx.Grid.Spacing * 0.5f;

    const bool solid = Creation.ActivePrimitive != BrushPrimitive::Plane;
    const float depthHalf = PendingDepthHalf(solid, Pending.DragDepthHalf, Pending.DepthFloorHalf);
    Pending.LastBuiltDepthHalf = depthHalf;

    Transform3f transform = Transform3f::Identity();
    transform.Rotation = Pending.Rotation;
    // The drag centered the brush for its own depth half; building with a
    // different half keeps the rest side fixed by shifting along the depth
    // direction instead of growing symmetrically.
    transform.Position = Pending.Center
        + PendingDepthDir(Pending.Rotation, Pending.DepthAxis)
              * (Pending.DepthSign * (depthHalf - Pending.DragDepthHalf));

    const std::span<const SelectableRef> selection = ctx.Selection.GetSelection();
    PendingPreviousSelection.assign(selection.begin(), selection.end());

    BrushMesh mesh = BuildPendingMesh(Creation, Pending, depthHalf);
    MeshLocalBounds(mesh, Pending.LastBuiltBoundsMin, Pending.LastBuiltBoundsMax);
    ApplyActiveMaterial(mesh, ctx.Resources.Active(AssetType::Material));
    PendingMaterial = ctx.Resources.Active(AssetType::Material);
    PendingEntity = ctx.Scene.CreateBrushFromMesh(transform, std::move(mesh));
    ctx.Preview.Clear();
    ctx.Selection.SetSelection({
        SelectableRef::EntitySelection(ctx.Scene.GetRegistry().Id, PendingEntity),
    });
    // ctx is the workspace-owned ToolContext every tool entry point receives,
    // so it outlives this scope; the scope itself is closed by CommitPending or
    // CancelPending before the tool leaves Pending.
    ctx.Commands.OpenPendingEdit([this, &ctx] { CancelPending(ctx); });
}

void BrushTool::RefreshPending(ToolContext& ctx)
{
    if (State != BrushToolState::Pending)
        return;
    if (!PendingEntity.IsValid())
        return;
    const BrushMesh* liveMesh = ctx.Scene.TryGetBrushMesh(PendingEntity);
    const Transform3f* live = ctx.Scene.TryGetLocalTransform(PendingEntity);
    if (liveMesh == nullptr || live == nullptr)
        return;

    // The live transform owns placement (gizmo edits to the pending brush
    // stick), and the live mesh's bounds own the extents: external mesh edits
    // (bounds handles, face drags) are adopted into the generation parameters
    // before regenerating, not wiped. The entity recenters on the adopted
    // bounds because generated primitives are origin-centered.
    Transform3f moved = *live;
    bool moveEntity = false;

    Vec3d liveMin;
    Vec3d liveMax;
    MeshLocalBounds(*liveMesh, liveMin, liveMax);
    if (!BoundsNearlyEqual(liveMin, liveMax, Pending.LastBuiltBoundsMin, Pending.LastBuiltBoundsMax))
    {
        const Vec3d center = (liveMin + liveMax) * 0.5f;
        for (int a = 0; a < 3; ++a)
            Pending.HalfExtents[a] = (liveMax[a] - liveMin[a]) * 0.5f;
        Pending.DragDepthHalf = Pending.HalfExtents[Pending.DepthAxis];
        Pending.LastBuiltDepthHalf = Pending.DragDepthHalf;
        if (center.SqrMagnitude() > 0.0f)
        {
            moved.Position = moved.TransformPoint(center);
            moveEntity = true;
        }
    }

    const bool solid = Creation.ActivePrimitive != BrushPrimitive::Plane;
    const float depthHalf = PendingDepthHalf(solid, Pending.DragDepthHalf, Pending.DepthFloorHalf);

    BrushMesh mesh = BuildPendingMesh(Creation, Pending, depthHalf);
    MeshLocalBounds(mesh, Pending.LastBuiltBoundsMin, Pending.LastBuiltBoundsMax);
    ApplyActiveMaterial(mesh, ctx.Resources.Active(AssetType::Material));
    PendingMaterial = ctx.Resources.Active(AssetType::Material);

    // Only a primitive-class depth change moves the entity beyond the adopted
    // recenter, and relatively, so the rest side stays where the drag put it.
    if (depthHalf != Pending.LastBuiltDepthHalf)
    {
        moved.Position += PendingDepthDir(moved.Rotation, Pending.DepthAxis)
            * (Pending.DepthSign * (depthHalf - Pending.LastBuiltDepthHalf)
               * moved.Scale[Pending.DepthAxis]);
        Pending.LastBuiltDepthHalf = depthHalf;
        moveEntity = true;
    }
    if (moveEntity)
        ctx.Scene.SetTransform(PendingEntity, moved);
    ctx.Scene.SetBrushMesh(PendingEntity, std::move(mesh));
}

bool BrushTool::PendingMaterialStale(const ToolContext& ctx) const
{
    return State == BrushToolState::Pending
        && ctx.Resources.Active(AssetType::Material).IsValid()
        && ctx.Resources.Active(AssetType::Material).Path != PendingMaterial.Path;
}

void BrushTool::CommitPending(ToolContext& ctx)
{
    if (State != BrushToolState::Pending)
        return;
    if (!PendingEntity.IsValid() || ctx.Scene.TryGetBrushMesh(PendingEntity) == nullptr)
    {
        ctx.Commands.ClosePendingEdit();
        State = BrushToolState::Idle;
        Pending = {};
        PendingEntity = {};
        PendingPreviousSelection.clear();
        return;
    }

    const EntityId entity = PendingEntity;
    ctx.Commands.ClosePendingEdit();
    State = BrushToolState::Idle;
    Pending = {};
    PendingEntity = {};
    PendingPreviousSelection.clear();
    ctx.Preview.Clear();
    // The brush the designer sees is adopted as made, by the same mutation path an operation takes.
    (void)Level.MutateLevel([entity](EditorDocument& document, EntityChangeRecorder& recorder) {
        recorder.Created(entity);
        document.MarkDirty();
        return EditorOperationOutcome::Ok({});
    });
}

void BrushTool::CancelPending(ToolContext& ctx)
{
    if (State != BrushToolState::Pending)
        return;
    ctx.Commands.ClosePendingEdit();
    State = BrushToolState::Idle;
    Pending = {};
    if (PendingEntity.IsValid())
        ctx.Scene.DestroyEntity(PendingEntity);
    PendingEntity = {};
    ctx.Preview.Clear();
    ctx.Selection.SetSelection(std::move(PendingPreviousSelection));
    PendingPreviousSelection.clear();
}

ITool::Shortcut BrushTool::GetShortcut() const { return { SDLK_B, {} }; }

std::span<const ITool::Variant> BrushTool::GetVariants() const
{
    return kPrimitiveVariants;
}

int BrushTool::GetActiveVariant(const ToolContext&) const
{
    for (std::size_t i = 0; i < kPrimitiveKinds.size(); ++i)
        if (kPrimitiveKinds[i] == Creation.ActivePrimitive)
            return static_cast<int>(i);
    return -1;
}

void BrushTool::SelectVariant(ToolContext& ctx, std::size_t index)
{
    if (index < kPrimitiveKinds.size())
        Creation.ActivePrimitive = kPrimitiveKinds[index];
    if (Creation.ActivePrimitive != BrushPrimitive::Outline)
        ClearOutline(ctx);
}

std::vector<PropertyNode> BrushTool::Parameters(const ToolContext& ctx) const
{
    std::vector<PropertyNode> nodes;
    nodes.push_back(ChoiceProperty("primitive", "Primitive", kPrimitiveNames,
                                   static_cast<std::size_t>(std::max(0, GetActiveVariant(ctx)))));
    if (Creation.ActivePrimitive == BrushPrimitive::Cylinder)
        nodes.push_back(NumberProperty("sides", "Sides", Creation.CylinderSides, 3, 64, 1));
    if (Creation.ActivePrimitive == BrushPrimitive::Plane)
        nodes.push_back(NumberProperty("subdivisions", "Subdivisions", Creation.PlaneSubdivisions, 1, 32, 1));
    nodes.push_back(ChoiceProperty("facing", "Facing", kFacingNames, Creation.Inner ? 1 : 0,
                                   "Inside-out brush (all normals flipped), for rooms seen from within"));
    return nodes;
}

PropertyEditResult BrushTool::SetParameter(ToolContext& ctx, std::string_view key, std::string_view value)
{
    BrushCreationSettings next = Creation;
    if (key == "primitive")
    {
        const std::optional<std::size_t> index = ParseChoice(value, kPrimitiveNames);
        if (!index)
            return PropertyEditResult::Refused;
        next.ActivePrimitive = kPrimitiveKinds[*index];
    }
    else if (key == "sides" || key == "subdivisions")
    {
        const bool sides = key == "sides";
        const std::optional<double> number = sides ? ParseNumber(value, 3, 64) : ParseNumber(value, 1, 32);
        if (!number)
            return PropertyEditResult::Refused;
        (sides ? next.CylinderSides : next.PlaneSubdivisions) = static_cast<int>(std::lround(*number));
    }
    else if (key == "facing")
    {
        const std::optional<std::size_t> index = ParseChoice(value, kFacingNames);
        if (!index)
            return PropertyEditResult::Refused;
        next.Inner = *index == 1;
    }
    else
    {
        return PropertyEditResult::Gone;
    }
    if (next.ActivePrimitive == Creation.ActivePrimitive && next.CylinderSides == Creation.CylinderSides
        && next.PlaneSubdivisions == Creation.PlaneSubdivisions && next.Inner == Creation.Inner)
        return PropertyEditResult::Unchanged;
    Creation = next;
    if (Creation.ActivePrimitive != BrushPrimitive::Outline)
        ClearOutline(ctx);
    if (HasPending())
        RefreshPending(ctx);
    return PropertyEditResult::Applied;
}

std::string BrushTool::Hint(const ToolContext&) const
{
    if (!OutlineRefusal.empty())
        return OutlineRefusal;
    if (!Corners.empty())
        return Corners.size() < 3 ? std::string("Click the next corner; Backspace takes one back, Esc starts over")
                                  : std::string("Click the first corner or press Enter to close the outline");
    if (HasPending())
        return "Enter applies, Esc discards";
    if (Creation.ActivePrimitive == BrushPrimitive::Outline)
        return "Click the outline's corners in a view";
    return "Drag in a view to create";
}

InputConsumed BrushTool::PlaceCorner(ToolContext& ctx, EditorViewport& viewport, Vec2d pos)
{
    OutlineRefusal.clear();
    if (Corners.empty())
    {
        // The first corner decides the plane, the depth and the rest side, as
        // a drag's press does.
        CornerPlane = ResolveBrushCreationPlane(ctx, viewport, pos, BrushPrimitive::Outline);
        if (!CornerPlane.has_value())
            return InputConsumed::No;
        CornerView = viewport.Id;
        Corners.push_back(CornerPlane->Anchor);
        ShowOutline(ctx, std::nullopt);
        return InputConsumed::Yes;
    }
    if (viewport.Id != CornerView)
        return InputConsumed::Yes; // the corners stay on the first view's plane
    const std::optional<Vec3d> corner = ctx.Picking.ProjectPointToPlane(viewport, pos, CornerPlane->Plane);
    if (!corner.has_value())
        return InputConsumed::Yes;
    const std::optional<ProjectedPoint> first = ViewportProjection(viewport).WorldToPixel(Corners.front());
    if (Corners.size() >= 3 && first.has_value() && Vec2d::Distance(first->Pixel, pos) <= kCloseOutlinePixels)
    {
        CloseOutline(ctx);
        return InputConsumed::Yes;
    }
    if (Vec3d::SqrDistance(*corner, Corners.back()) > 0.0f)
        Corners.push_back(*corner);
    ShowOutline(ctx, std::nullopt);
    return InputConsumed::Yes;
}

void BrushTool::ShowOutline(ToolContext& ctx, const std::optional<Vec3d>& cursor)
{
    // The corners so far, and the cursor as the next, drawn as one face.
    BrushMesh mesh;
    BrushFace face;
    for (const Vec3d& corner : Corners)
    {
        face.Loop.push_back(static_cast<std::uint32_t>(mesh.Vertices.size()));
        mesh.Vertices.push_back(BrushVertex{ corner });
    }
    if (cursor.has_value() && Vec3d::SqrDistance(*cursor, Corners.back()) > 0.0f)
    {
        face.Loop.push_back(static_cast<std::uint32_t>(mesh.Vertices.size()));
        mesh.Vertices.push_back(BrushVertex{ *cursor });
    }
    if (face.Loop.size() < 2)
    {
        ctx.Preview.Clear();
        return;
    }
    mesh.Faces.push_back(std::move(face));
    ctx.Preview.SetMesh(Transform3f::Identity(), std::move(mesh));
}

void BrushTool::CloseOutline(ToolContext& ctx)
{
    if (Corners.size() < 3 || !CornerPlane.has_value())
        return;
    const BrushCreationPlane& plane = *CornerPlane;
    // The brush's own frame, as a drag would place it: world axes on a
    // world-aligned plane, the grid frame (depth on local Y) on any other.
    const int depthAxis = plane.FrameAligned ? plane.DepthAxis : 1;
    const Quatf rotation = plane.FrameAligned
        ? Quatf::Identity()
        : Quatf::FromBasis(plane.Plane.AxisU, plane.Plane.AxisV.Cross(plane.Plane.AxisU), plane.Plane.AxisV);
    const int a = depthAxis == 0 ? 1 : 0;
    const int b = depthAxis == 2 ? 1 : 2;

    const Quatf toLocal = rotation.Inverse();
    std::vector<Vec3d> local;
    Vec3d min = toLocal.RotateVector(Corners.front());
    Vec3d max = min;
    for (const Vec3d& corner : Corners)
    {
        local.push_back(toLocal.RotateVector(corner));
        for (int axis : { a, b })
        {
            min[axis] = std::min(min[axis], local.back()[axis]);
            max[axis] = std::max(max[axis], local.back()[axis]);
        }
    }
    const Vec3d half = (max - min) * 0.5f;
    if (half[a] <= 0.0f || half[b] <= 0.0f)
    {
        OutlineRefusal = "The corners lie on one line; click a corner off it";
        return;
    }
    Vec3d middle = (min + max) * 0.5f;
    middle[depthAxis] = local.front()[depthAxis];

    PendingBrush pending{};
    for (const Vec3d& p : local)
        pending.Outline.push_back(
            Vec2dd{ (p[a] - middle[a]) / static_cast<double>(half[a]), (p[b] - middle[b]) / static_cast<double>(half[b]) });
    pending.HalfExtents[a] = half[a];
    pending.HalfExtents[b] = half[b];
    pending.HalfExtents[depthAxis] = plane.DepthHalf;
    if (!BrushOps::MakePrism(pending.HalfExtents, depthAxis, pending.Outline).has_value())
    {
        OutlineRefusal = "The outline crosses itself; Backspace takes corners back";
        return;
    }
    pending.Center = rotation.RotateVector(middle) + plane.DepthDir * (plane.DepthCenter - plane.Anchor.Dot(plane.DepthDir));
    pending.Rotation = rotation;
    pending.DepthAxis = depthAxis;
    pending.DragDepthHalf = plane.DepthHalf;
    // The rest side is measured along DepthDir; the brush keeps it along its
    // own depth axis, as BrushCreateDragInteraction re-signs it.
    Vec3d localDepth{};
    localDepth[depthAxis] = 1.0f;
    pending.DepthSign = rotation.RotateVector(localDepth).Dot(plane.DepthDir) < 0.0f ? -plane.DepthSign : plane.DepthSign;

    ClearOutline(ctx);
    SetPending(ctx, pending);
}

void BrushTool::ClearOutline(ToolContext& ctx)
{
    if (Corners.empty() && !CornerPlane.has_value())
        return;
    Corners.clear();
    CornerPlane.reset();
    OutlineRefusal.clear();
    ctx.Preview.Clear();
}
