#include "EditorWorkspace.h"

#include "brush/BrushEvaluation.h"
#include "brush/BrushModifier.h"

#include <cstdio>

#include "EscapePolicy.h"

#include "BrushManipulationSink.h"
#include "editmodes/ManipulatorSession.h"
#include "tools/ToolRegistry.h"

#include "EditorTheme.h"
#include "authoring/GameplayVocabularyAdapters.h"
#include "authoring/EntitySlotsEditorAdapter.h"
#include "authoring/EquipmentStateEditorAdapter.h"
#include "authoring/HeldEditorAdapter.h"
#include "authoring/JointEditorAdapter.h"
#include "authoring/LogicGraphEditorAdapter.h"
#include "authoring/BrushModifierEditorAdapter.h"

#include "authoring/ColliderEditorAdapter.h"
#include "authoring/DecalEditorAdapter.h"
#include "authoring/ResponsesEditorAdapter.h"
#include "authoring/CharacterFactEditorAdapters.h"
#include "authoring/LinkEditorAdapters.h"
#include "authoring/SplineEditorAdapter.h"
#include "authoring/SplineFollowerEditorAdapter.h"
#include "authoring/SplineStopsEditorAdapter.h"
#include "authoring/WorldDockEditorAdapter.h"
#include "brush/BrushBounds.h"
#include "document/EditorScene.h"
#include "document/SelectionBounds.h"
#include "document/commands/DeleteEntityCommand.h"
#include "document/commands/DetachSharedBrushCommand.h"
#include "document/commands/DeferredCreateBrushCommand.h"
#include "document/commands/DuplicateEntitiesCommand.h"
#include "document/commands/MergeBrushesCommand.h"
#include "document/commands/SeparateFacesCommand.h"
#include "commands/CompositeCommand.h"
#include "document/commands/SetBrushOriginCommand.h"
#include "document/tools/BrushTool.h"
#include "document/tools/EdgeCutTool.h"
#include "document/tools/FaceCarveTool.h"
#include "document/tools/SelectTool.h"
#include "meshedit/ElementGeometry.h"
#include "meshedit/ElementRefs.h"
#include "meshedit/SelectionConversion.h"
#include "overlay/PlacementMarks.h"
#include "overlay/SelectionLabels.h"
#include "GridEditing.h"
#include "viewport/GridFrame.h"
#include "selection/SelectionFold.h"
#include "selection/commands/SelectCommand.h"
#include "viewport/CameraFraming.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>

#include <math/LargestAxis.h>
#include <math/geometry/3d/Aabb3d.h>

#include <memory>
#include <span>
#include <utility>
#include <vector>

EditorWorkspace::EditorWorkspace(LoggingProvider& logging, CommandStack& commands)
    : World(logging)
    , Selection(LevelSelection)
    , MeshEdit(logging)
    , Commands(commands)
    , Actions(World, Selection, Layout, commands, MeshEdit, BridgeEdit,
              [this] { return static_cast<IMeshEditTarget*>(Interaction.Sink.get()); },
              MakeDuplicateRemap())
{
    World.OnSaveUserState = [this](JsonValue::Object& state) { WriteWorldViewSettings(WorldView, state); };
    World.OnLoadUserState = [this](const JsonValue& state) { ReadWorldViewSettings(state, WorldView); };
    StagedElementEdits = {
        RegisterPendingEdit({
            [this] { return BridgeEdit.HasPending(); },
            [this] { BridgeEdit.Commit(Commands, Selection); },
            [this] { BridgeEdit.Cancel(Commands); },
        }),
        RegisterPendingEdit({
            [this] { return ElementEdit.HasPendingInset() || ElementEdit.HasPendingBevel(); },
            [this] { ElementEdit.Commit(Commands); },
            [this] { ElementEdit.Cancel(Commands); },
        }),
    };
    Build();
}

EditorWorkspace::~EditorWorkspace() = default;

std::shared_ptr<const EditorWorkspace::PendingEditHooks> EditorWorkspace::RegisterPendingEdit(PendingEditHooks hooks)
{
    auto token = std::make_shared<const PendingEditHooks>(std::move(hooks));
    PendingEdits.push_back(token);
    return token;
}

std::vector<std::shared_ptr<const EditorWorkspace::PendingEditHooks>> EditorWorkspace::LivePendingEdits()
{
    std::erase_if(PendingEdits, [](const std::weak_ptr<const PendingEditHooks>& hooks) { return hooks.expired(); });
    std::vector<std::shared_ptr<const PendingEditHooks>> live;
    for (const std::weak_ptr<const PendingEditHooks>& hooks : PendingEdits)
        if (std::shared_ptr<const PendingEditHooks> held = hooks.lock())
            live.push_back(std::move(held));
    return live;
}

bool EditorWorkspace::HasPendingEdit() const
{
    for (const std::weak_ptr<const PendingEditHooks>& hooks : PendingEdits)
        if (const std::shared_ptr<const PendingEditHooks> held = hooks.lock(); held != nullptr && held->HasPending())
            return true;
    return false;
}

std::function<void(std::vector<EntitySnapshot>&)> EditorWorkspace::MakeDuplicateRemap()
{
    // Copies of world docks and links must not share the original's minted ids.
    // Every duplicate route (menu, gizmo drag, repeat) goes through this, so a
    // route cannot quietly skip the remap and produce colliding identity.
    return [this](std::vector<EntitySnapshot>& snapshots)
    { RemapWorldConnectionDuplicateSnapshots(World, snapshots); };
}

void EditorWorkspace::BuildInteractionState()
{
    Interaction.Rebuild(
        WorkspaceInteractionInputs{
            World,
            Level,
            LevelSelection,
            Selection,
            Picking,
            MeshEdit,
            Layout,
            Pivot,
            *Affordances,
            ToolAuthoringSettings{ Grid, Resources },
            MakeDuplicateRemap(),
            // A committed duplicate (the gizmo Shift-drag) becomes the repeatable
            // action: Ctrl+R re-duplicates the current selection at the same offset.
            [this](Vec3d offset) { Actions.RecordRepeatableDuplicate(offset); },
        },
        Commands);
}

void EditorWorkspace::CancelOpenEdits()
{
    Interaction.CancelGestures();
    // Every preview stages state in a document: the bridge owns an entity in the
    // scene it was begun in, the element edit holds the pre-edit meshes. Cancel
    // them (rather than dropping the stack under them) so the staged state is
    // reverted while the document that holds it is still alive.
    for (const std::shared_ptr<const PendingEditHooks>& pending : LivePendingEdits())
        pending->Cancel();
}

// What is then deleted comes back as it was before the drag, and not as the drag showed it.
void EditorWorkspace::CancelPreviews()
{
    if (Interaction.Interactions.IsActive())
        Interaction.CancelGestures();
    for (const std::shared_ptr<const PendingEditHooks>& pending : LivePendingEdits())
        pending->Cancel();
}

void EditorWorkspace::CancelDocumentTransactions()
{
    CancelOpenEdits();
    Commands.Clear();
}

void EditorWorkspace::ResolvePendingEdits()
{
    // Commit, not cancel: a live preview is what the user is looking at, and
    // persisting the document behind their back with that geometry missing
    // would be the surprising outcome. Each resolution is its own undo step, so
    // an unwanted commit is one Ctrl+Z away. Tools whose preview is a hover
    // artifact rather than placed work revert instead (see ITool::CommitPending).
    Interaction.CommitActiveTool();
    for (const std::shared_ptr<const PendingEditHooks>& pending : LivePendingEdits())
        pending->Commit();
}

// Points the selection at the focused document: identity comes from that
// document's index, and a rebuild of its projection retargets the live
// selection instead of leaving it holding recreated entities' dead handles.
void EditorWorkspace::BindSelectionToActiveDocument()
{
    EditorDocument& document = ActiveDocument();
    Selection.BindDocument(&document.GetScene().GetRegistry().Components);
    document.SetHandleObserver([this] { Selection.RetargetToDocument(); });
}

void EditorWorkspace::ResetInteractionState()
{
    CancelDocumentTransactions();
    Selection.ClearSelection();

    // The selection addresses one document, so identity stamping and handle
    // resolution follow the focus. Rebinding before the tools rebuild means a
    // ref picked in the new document is identified from its first frame.
    BindSelectionToActiveDocument();

    // Transient view/interaction state that may reference the outgoing document.
    Interaction.ClearTransient();
    WorldView.ListenFrom.reset();
    Pivot = {};

    BuildInteractionState();
}

void EditorWorkspace::Build()
{
    Affordances = std::make_unique<EditorAffordanceService>(
        World, Selection, Commands, Grid);
    Affordances->Registry().Register(MakeWorldDockEditorAdapter());
    Affordances->Registry().Register(MakeWorldLinkEditorAdapter());
    Affordances->Registry().Register(MakeLinkApertureEditorAdapter());
    Affordances->Registry().Register(MakeBrushModifierEditorAdapter());
    Affordances->Registry().Register(MakeGameplayTagEditorAdapter());
    Affordances->Registry().Register(MakeAttributeSetEditorAdapter());
    Affordances->Registry().Register(MakeAbilityGrantsEditorAdapter());
    Affordances->Registry().Register(MakeItemEntryEditorAdapter());
    Affordances->Registry().Register(MakeHeldEditorAdapter());
    Affordances->Registry().Register(MakeEquipmentStateEditorAdapter());
    Affordances->Registry().Register(MakeResponsesEditorAdapter());
    Affordances->Registry().Register(MakeEntitySlotsEditorAdapter());
    Affordances->Registry().Register(MakeLogicGraphEditorAdapter());
    Affordances->Registry().Register(MakeStrideCycleEditorAdapter());
    Affordances->Registry().Register(MakeImmersionEditorAdapter());
    Affordances->Registry().Register(MakeColliderEditorAdapter());
    Affordances->Registry().Register(MakeJointEditorAdapter());
    Affordances->Registry().Register(MakeDecalEditorAdapter());
    Affordances->Registry().Register(MakeSplineEditorAdapter());
    Affordances->Registry().Register(MakeSplineFollowerEditorAdapter());
    Affordances->Registry().Register(MakeSplineStopsEditorAdapter());
    CreationRecipes.Register("world_dock", std::make_unique<WorldDockRecipe>());
    Picking.SetEntityProxyProvider(
        [this](const EditorViewport& viewport, Vec2d point, const Ray3d& ray, const EditorScene& scene)
        { return Affordances->Pick(viewport, point, ray, scene); });
    // View > Cutters off leaves the violet cutters undrawn. One being edited
    // still shows its outline and handles, so those stay grabbable.
    Picking.SetUndrawnQuery(
        [this](const EditorScene& scene, EntityId entity)
        {
            if (WorldView.ShowCutters || !scene.IsCutter(entity) || scene.RoleOf(entity) != BrushRole::Volume)
                return false;
            return MeshEdit.GetElementKind() == MeshElementKind::Object
                || std::ranges::none_of(Selection.GetSelection(),
                                        [&](const SelectableRef& ref) { return ref.Entity == entity; });
        });

    BuildInteractionState();

    // Anything that leaves a different document under the editing stack (zone
    // focus, world scene focus, new, open, close to legacy) lands here, so the
    // stack rebinds from one place instead of each caller arranging it.
    World.OnEditedDocumentChanged = [this] { ResetInteractionState(); };
    BindSelectionToActiveDocument();

    // The documents a preview staged state into are about to be destroyed.
    // Unwind now, while they are still alive; the rebuild follows from the
    // focus change or the file action once the new documents exist.
    World.OnWillReplaceDocuments = [this] { CancelDocumentTransactions(); };

    // An unload destroys a zone document that queued commands may still
    // reference (the cross-zone move holds two documents). Clearing the stack
    // would drop an open pending edit's cancel without running it, stranding the
    // preview in the focus document (which the unload leaves alive), so cancel
    // the live transactions first. Focus is unchanged, so tools and selection stay.
    World.OnZoneUnloaded = [this](ZoneId) { CancelDocumentTransactions(); };

    // The transient pivot is per-selection: any selection change resets it to
    // the computed center AND leaves pivot-editing (clicking another object
    // means the user is done placing this pivot).
    PivotObserver = Selection.Subscribe(
        [this](const SelectionSnapshot&)
        {
            Pivot.Override.reset();
            Pivot.Editing = false;
        });

    // A selection of plain entities only (no brush, no element refs) cannot be
    // edited in a mesh-element mode: drop back to Object so the new selection is
    // immediately workable. Runs inside selection Notify; it must not mutate the
    // selection (SetElementKind only touches mode state).
    ModeObserver = Selection.Subscribe(
        [this](const SelectionSnapshot& snapshot)
        {
            if (snapshot.Items.empty() || MeshEdit.GetElementKind() == MeshElementKind::Object)
                return;
            const EditorScene& scene = ActiveDocument().GetScene();
            for (const SelectableRef& ref : snapshot.Items)
                if (ref.IsMeshElement() || (ref.IsEntity() && scene.TryGetBrushMesh(ref.Entity) != nullptr))
                    return;
            MeshEdit.SetElementKind(MeshElementKind::Object);
        });

    ZoneSelectionObserver = Selection.Subscribe(
        [this](const SelectionSnapshot& snapshot)
        {
            if (!snapshot.Items.empty())
                (void)World.SelectZone(ZoneId{});
        });

    // Element-kind changes carry the selection into the new kind, then restore
    // the gizmo last used in the entered context. Resolves this->Manipulators at
    // fire time, so it survives session rebuilds.
    MeshEdit.SetElementKindObserver([this](MeshElementKind next)
    {
        ConvertSelectionToKind(next);
        Interaction.Manipulators->OnElementKindChanged(next);
    });
}

void EditorWorkspace::ConvertSelectionToKind(MeshElementKind next)
{
    const SelectionSnapshot current = Selection.GetSnapshot();
    const EditorScene& scene = ActiveDocument().GetScene();

    std::vector<SelectableRef> converted;
    converted.reserve(current.Items.size());
    bool anyConverted = false;
    const auto appendUnique = [&](SelectableRef ref)
    {
        if (std::find(converted.begin(), converted.end(), ref) == converted.end())
            converted.push_back(ref);
    };

    for (const SelectableRef& ref : current.Items)
    {
        const BrushMesh* mesh = ref.IsMeshElement() ? scene.TryGetBrushMesh(ref.Entity) : nullptr;
        if (mesh == nullptr)
        {
            appendUnique(ref);
            continue;
        }
        for (SelectableRef out : ConvertElementRefs(*mesh, std::span(&ref, 1), next))
        {
            anyConverted |= out != ref;
            appendUnique(out);
        }
    }

    // Only touch the selection when something actually changed kind: the
    // plain-entity fallback to Object fires from inside a selection
    // notification, and re-notifying there would recurse.
    if (!anyConverted)
        return;

    SelectionSnapshot snapshot;
    snapshot.Items = std::move(converted);
    snapshot.Primary = snapshot.Items.empty() ? SelectableRef{} : snapshot.Items.back();
    Selection.ApplySnapshot(std::move(snapshot));
}

void EditorWorkspace::SelectAll()
{

    const EditorScene& scene = ActiveDocument().GetScene();
    const MeshElementKind kind = MeshEdit.GetElementKind();
    const RegistryId registry = scene.GetRegistry().Id;

    std::vector<SelectableRef> gathered;
    if (kind == MeshElementKind::Object)
    {
        for (EntityId entity : scene.GetAllEntities())
            if (scene.IsEntityEffectivelyVisible(entity) && !scene.IsEntityEffectivelyLocked(entity))
                gathered.push_back(SelectableRef::EntitySelection(registry, entity));
    }
    else
    {
        // Every element of the current kind on each brush the selection touches
        // (entity refs and element refs both name their entity).
        std::vector<EntityId> entities;
        for (const SelectableRef& ref : Selection.GetSelection())
            if (ref.Entity.IsValid() && std::find(entities.begin(), entities.end(), ref.Entity) == entities.end())
                entities.push_back(ref.Entity);
        for (EntityId entity : entities)
        {
            const BrushMesh* mesh = scene.TryGetBrushMesh(entity);
            const Transform3f* transform = scene.TryGetWorldTransform(entity);
            if (mesh == nullptr || transform == nullptr)
                continue;
            std::vector<SelectableRef> refs = RefsToAllElements(*mesh, *transform, registry, entity, kind);
            gathered.insert(gathered.end(), refs.begin(), refs.end());
        }
    }

    if (gathered.empty())
        return;

    SelectionSnapshot snapshot = SelectionFold::Apply({}, gathered, SelectionFold::Op::Replace);
    Commands.Execute(std::make_unique<SelectCommand>(Selection, std::move(snapshot)));
}

void EditorWorkspace::SyncOrthoViewsToGridFrame()
{
    GridEditing::SyncOrthoViews(Grid, Layout);
}

void EditorWorkspace::SetGridOriginToSelection()
{
    GridEditing::SetOriginToSelection(Grid, ActiveDocument().GetScene(), Selection.GetSelection());
}

bool EditorWorkspace::FrameSelection()
{
    EditorViewport* view = Layout.Active();
    const std::optional<Aabb3d> bounds = SelectionWorldBounds(ActiveDocument().GetScene(), Selection.GetSelection());
    if (view == nullptr || !bounds.has_value())
        return false;
    FrameBounds(view->Camera, *bounds);
    return true;
}

void EditorWorkspace::ToggleListening()
{
    if (WorldView.ListenFrom)
    {
        WorldView.ListenFrom.reset();
        return;
    }
    // Only the perspective camera has a real position; the others look along an axis.
    if (const EditorViewport* view = Layout.FindFacing(ViewportOrientation::Perspective))
        WorldView.ListenFrom = view->Camera.Position;
}

void EditorWorkspace::AlignGridToSelectedFace()
{
    GridEditing::AlignToSelectedFace(Grid, ActiveDocument().GetScene(), Selection.GetSelection(),
                                     Selection.GetPrimarySelection());
}

void EditorWorkspace::RotateGridInPlane(float degrees)
{
    GridFrame::RotateInPlane(Grid, degrees);
}

void EditorWorkspace::ResetGrid()
{
    Grid.ResetFrame();
}

void EditorWorkspace::EscapeStep()
{

    bool hasElementRefs = false;
    for (const SelectableRef& ref : Selection.GetSelection())
        if (ref.IsMeshElement())
        {
            hasElementRefs = true;
            break;
        }

    switch (NextEscapeAction(EscapeContext{
                .HasPendingEdit = HasPendingEdit(),
                .GridOriginEditing = Interaction.Manipulators->IsEditingGridOrigin(),
                .PivotEditing = Pivot.Editing,
                .HasElementRefs = hasElementRefs,
                .ElementKind = MeshEdit.GetElementKind(),
                .HasSelection = !Selection.GetSelection().empty(),
            }))
    {
    case EscapeAction::CancelPendingEdit:
        for (const std::shared_ptr<const PendingEditHooks>& pending : LivePendingEdits())
            pending->Cancel();
        break;
    case EscapeAction::CancelGridOriginEdit:
        Interaction.Manipulators->SetEditingGridOrigin(false);
        break;
    case EscapeAction::CancelPivotEdit:
        Interaction.Manipulators->SetEditingPivot(false);
        break;
    case EscapeAction::ClearElementSelection:
    {
        SelectionSnapshot entitiesOnly;
        for (const SelectableRef& ref : Selection.GetSelection())
            if (ref.IsEntity())
                entitiesOnly.Items.push_back(ref);
        entitiesOnly.Primary = entitiesOnly.Items.empty() ? SelectableRef{} : entitiesOnly.Items.back();
        Commands.Execute(std::make_unique<SelectCommand>(Selection, std::move(entitiesOnly)));
        break;
    }
    case EscapeAction::DropToObjectMode:
        MeshEdit.SetElementKind(MeshElementKind::Object);
        break;
    case EscapeAction::ClearSelection:
        Commands.Execute(std::make_unique<SelectCommand>(Selection, SelectionSnapshot{}));
        break;
    case EscapeAction::None:
        break;
    }
}

void EditorWorkspace::UpdateOverlay()
{
    Interaction.Overlay.Labels.clear();
    Interaction.Overlay.HearingLines.clear();

    // Union the world bounds of every selected brush, so the dimension labels
    // describe the selection's extents as one box.
    const EditorScene& scene = ActiveDocument().GetScene();
    Aabb3d bounds = Aabb3d::Empty();
    for (const SelectableRef& ref : Selection.GetSelection())
    {
        if (!ref.IsEntity())
            continue;
        if (const std::optional<Aabb3d> entityBounds = scene.EvaluatedWorldBounds(ref.Entity))
            bounds.ExpandToInclude(*entityBounds);
    }

    // Appended, not assigned: clear() above keeps the vector's capacity, and a
    // move-assign here would throw that away every frame.
    if (bounds.IsValid())
        AppendSelectionDimensionLabels(bounds, EditorTheme::DimensionLabel,
                                       Interaction.Overlay.Labels);

    // Modifier readouts for the selected brushes, placed from what evaluation
    // resolved: an array's count and gap at the end of its run, a mirror's
    // axis and source on its plane.
    for (const SelectableRef& ref : Selection.GetSelection())
    {
        if (!ref.IsEntity())
            continue;
        const BrushModifierStack* modifiers = scene.TryGetBrushModifiers(ref.Entity);
        const BrushEvaluated* evaluated = scene.TryGetBrushPieces(ref.Entity);
        const Transform3f* transform = scene.TryGetWorldTransform(ref.Entity);
        if (modifiers == nullptr || evaluated == nullptr || transform == nullptr)
            continue;
        for (std::size_t i = 0; i < modifiers->size() && i < evaluated->Stages.size(); ++i)
        {
            const BrushStageResolution& stage = evaluated->Stages[i];
            if (!stage.Applied || !stage.InputBounds.IsValid())
                continue;
            LabelRequest label;
            label.Color = EditorTheme::DimensionLabel;
            if (const auto* array = std::get_if<ArrayModifier>(&(*modifiers)[i].Params))
            {
                const Vec3d end = stage.InputBounds.Center()
                    + stage.ArrayStep * static_cast<float>(std::max(1, array->Count) - 1);
                label.World = transform->TransformPoint(end);
                char text[64];
                if (array->Placement == ArrayPlacement::RelativeToBounds)
                    std::snprintf(text, sizeof(text), "\xC3\x97%d \xC2\xB7 gap %.3g", array->Count, array->Spacing);
                else
                    std::snprintf(text, sizeof(text), "\xC3\x97%d", array->Count);
                label.Text = text;
            }
            else if (const auto* mirror = std::get_if<MirrorModifier>(&(*modifiers)[i].Params))
            {
                label.World = transform->TransformPoint(
                    stage.MirrorPlane.ClosestPoint(stage.InputBounds.Center()));
                const char* axis = mirror->Axis == LocalAxis::Y ? "Y" : mirror->Axis == LocalAxis::Z ? "Z" : "X";
                label.Text = std::string("Mirror ") + axis
                    + (mirror->Source == MirrorPlaneSource::Origin ? " \xC2\xB7 origin"
                       : mirror->Source == MirrorPlaneSource::BoundsCenter ? " \xC2\xB7 bounds" : "");
            }
            Interaction.Overlay.Labels.push_back(std::move(label));
        }
    }

    // Zone name labels ride the same per-frame label rebuild as the dimension
    // text, anchored at each zone box's top center.
    if (World.IsWorld() && (WorldView.ShowZoneBounds || WorldView.ShowZoneGraph))
    {
        for (const ZoneHeader& zone : World.Manifest().Zones)
        {
            if (!zone.Bounds.IsValid())
                continue;
            const Vec3d center = zone.Bounds.Center();
            LabelRequest label;
            label.World = Vec3d(center.X, zone.Bounds.Max.Y, center.Z);
            label.Color = World.FocusZone() == zone.Id ? EditorTheme::Selection
                                                       : EditorTheme::BoundsBox;
            label.Text = zone.Name;
            Interaction.Overlay.Labels.push_back(std::move(label));
        }
    }

    Interaction.Overlay.Markers.clear();
    if (Affordances)
    {
        ViewportAffordanceOutput affordances;
        Affordances->Build(affordances);
        Interaction.Overlay.Labels.insert(Interaction.Overlay.Labels.end(),
                              std::make_move_iterator(affordances.Labels.begin()),
                              std::make_move_iterator(affordances.Labels.end()));
        const RegistryId registry = World.FocusDocument().GetScene().GetRegistry().Id;
        for (const EditorMarker& marker : affordances.Markers)
            Interaction.Overlay.Markers.push_back({
                .World = marker.World,
                .Icon = marker.Icon,
                .Selected = Selection.Contains(SelectableRef::EntitySelection(registry, marker.Entity)),
            });
    }
    AppendPlacementMarks(Interaction.Placement, Grid.Spacing, Interaction.Overlay);
}

void EditorWorkspace::SetSelectedBrushOriginToPivot()
{
    if (!Pivot.Override.has_value())
        return;

    const SelectableRef primary = Selection.GetPrimarySelection();
    if (!primary.IsEntity())
        return;

    if (auto command = MakeSetBrushOriginCommand(ActiveDocument().GetScene(), primary.Entity, *Pivot.Override))
    {
        Commands.Execute(std::move(command));
        Pivot.Override.reset(); // the origin is now the pivot; drop the transient
    }
}

void EditorWorkspace::SetSelectedBrushOrigin(OriginAnchor anchor)
{

    EntityId entity = {};
    std::optional<Vec3d> point;

    if (anchor == OriginAnchor::SelectedVertex)
    {
        // The first selected vertex wins; the origin lands exactly on it.
        if (Interaction.Sink == nullptr)
            return;
        for (const SelectableRef& ref : Selection.GetSelection())
        {
            if (!ref.IsVertex())
                continue;
            const std::optional<MeshEditTargetMesh> resolved = Interaction.Sink->ResolveMesh(ref.Entity);
            if (!resolved.has_value() || resolved->Mesh == nullptr)
                continue;
            point = ElementCenter(*resolved->Mesh, resolved->Transform, ref);
            entity = ref.Entity;
            break;
        }
    }
    else
    {
        entity = Selection.GetPrimarySelection().Entity;
        const EditorScene& scene = ActiveDocument().GetScene();
        const BrushMesh* mesh = scene.TryGetBrushMesh(entity);
        const Transform3f* transform = scene.TryGetWorldTransform(entity);
        if (mesh != nullptr && transform != nullptr && !mesh->Vertices.empty())
        {
            // The box in the brush's own frame: the world box of a turned brush
            // has its corners out in the open, off the brush.
            const Aabb3d bounds = BrushWorldBounds(*mesh, Transform3f::Identity());
            point = transform->TransformPoint(anchor == OriginAnchor::BoundsCenter ? bounds.Center() : bounds.Min);

            // The bounds min of freeform geometry rarely sits on a lattice
            // point; land the origin on the finest grid so the brush stays
            // grid-addressable afterwards. A brush turned off the world axes
            // has no grid to be addressable on, so its corner is taken exactly.
            const auto onWorldAxis = [&](Vec3d axis) {
                return LargestAxis(transform->Rotation.RotateVector(axis)) > 1.0f - 1.0e-6f;
            };
            if (anchor == OriginAnchor::BoundsMinCorner && onWorldAxis({ 1, 0, 0 }) && onWorldAxis({ 0, 1, 0 }))
            {
                const auto snap = [](float x)
                { return std::round(x / GridSettings::kMinSpacing) * GridSettings::kMinSpacing; };
                point = Vec3d{ snap(point->X), snap(point->Y), snap(point->Z) };
            }
        }
    }

    if (!point.has_value())
        return;

    if (auto command = MakeSetBrushOriginCommand(ActiveDocument().GetScene(), entity, *point))
    {
        Commands.Execute(std::move(command));
        Pivot.Override.reset(); // the pivot tracked the old origin; drop the transient
    }
}

void EditorWorkspace::ApplyActiveMaterialToSelectedFaces()
{
    const AssetRef& material = Resources.Active(AssetType::Material);
    if (!material.IsValid() || Interaction.Sink == nullptr)
        return;
    ApplyMaterialToSelectedFaces(*Interaction.Sink, Selection, Commands, material);
}

void EditorWorkspace::CopySelectedFaceProjection()
{
    if (Interaction.Sink == nullptr)
        return;
    if (auto copied = ::CopySelectedFaceProjection(*Interaction.Sink, Selection))
        UvClipboard = std::move(copied);
}

void EditorWorkspace::PasteFaceProjectionToSelection()
{
    if (!UvClipboard.has_value() || Interaction.Sink == nullptr)
        return;
    PasteFaceProjection(*Interaction.Sink, Selection, Commands, *UvClipboard);
}

EditorWorkspace::Deletion EditorWorkspace::DeleteSelection()
{
    CancelPreviews();
    const SelectionSnapshot selection = Selection.GetSnapshot();
    std::vector<EntityId> entities;
    for (const SelectableRef& ref : selection.Items)
        if (ref.Kind == SelectableKind::Entity && ref.Entity.IsValid())
            entities.push_back(ref.Entity);

    // An element of an object going whole goes with it.
    SelectionSnapshot faces;
    SelectionSnapshot edges;
    bool vertices = false;
    for (const SelectableRef& ref : selection.Items)
    {
        if (!ref.IsMeshElement() || std::ranges::find(entities, ref.Entity) != entities.end())
            continue;
        if (ref.IsFace())
            faces.Items.push_back(ref);
        else if (ref.IsEdge())
            edges.Items.push_back(ref);
        else
            vertices = true;
    }

    std::string whyNot = vertices ? "Vertices can't be deleted: weld them, or delete the faces they bound." : "";
    std::vector<std::unique_ptr<ICommand>> steps;
    const SelectionSnapshot& elements = faces.Items.empty() ? edges : faces;
    bool elementsWent = false;
    if (!elements.Items.empty() && Interaction.Sink != nullptr)
    {
        const MeshEditVerb verb = faces.Items.empty() ? MeshEditVerb::DissolveEdge : MeshEditVerb::Delete;
        if (std::unique_ptr<ICommand> command = MeshEdit.ApplyVerb(*Interaction.Sink, elements, verb, {}, &whyNot))
        {
            steps.push_back(std::move(command));
            elementsWent = true;
        }
    }
    if (!entities.empty())
        steps.push_back(MakeDeleteEntitiesCommand(entities, ActiveDocument().GetScene(), ActiveDocument(), Selection));

    if (steps.empty())
        return { whyNot.empty() ? Deletion::Result::NothingSelected : Deletion::Result::Refused, std::move(whyNot) };
    Commands.Execute(steps.size() == 1 ? std::move(steps.front())
                                       : std::make_unique<CompositeCommand>(std::move(steps)));
    if (elementsWent)
        Selection.ClearMeshElementSelections();
    return { Deletion::Result::Deleted, std::move(whyNot) };
}

void EditorWorkspace::DissolveSelectedEdges()
{
    if (Interaction.Sink == nullptr)
        return;
    if (auto command = MeshEdit.ApplyVerb(*Interaction.Sink, Selection.GetSnapshot(), MeshEditVerb::DissolveEdge, {}))
    {
        Commands.Execute(std::move(command));
        Selection.ClearMeshElementSelections();
    }
}

void EditorWorkspace::BeginInsetOnSelectedFaces(float distance)
{
    if (Interaction.Sink == nullptr)
        return;
    ElementEdit.BeginInset(*Interaction.Sink, Commands, Selection.GetSelection(), distance);
}

void EditorWorkspace::BeginBevelOnSelectedEdges(float width, int segments)
{
    if (Interaction.Sink == nullptr)
        return;
    ElementEdit.BeginBevel(*Interaction.Sink, Commands, Selection.GetSelection(), width, segments);
}

bool EditorWorkspace::HasStagedElementEdit() const
{
    return std::ranges::any_of(StagedElementEdits, [](const auto& staged) { return staged->HasPending(); });
}

void EditorWorkspace::CommitStagedElementEdit()
{
    for (const std::shared_ptr<const PendingEditHooks>& staged : StagedElementEdits)
        if (staged->HasPending())
            staged->Commit();
}

void EditorWorkspace::CancelStagedElementEdit()
{
    for (const std::shared_ptr<const PendingEditHooks>& staged : StagedElementEdits)
        if (staged->HasPending())
            staged->Cancel();
}
