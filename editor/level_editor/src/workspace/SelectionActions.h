#pragma once

#include "PendingBridgeEdit.h"

#include "brush/BrushMesh.h"
#include "document/EntitySnapshot.h"

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <string>
#include <vector>

class CommandStack;
class EditorScene;
class LoggingProvider;
class MeshEditService;
class SelectionService;
class ViewportLayout;
class WorldDocument;
struct IMeshEditTarget;
struct RuntimeAssets;

// The verbs that act on the current selection as a whole: copy it, join it,
// split it, bake it. They share one shape (read the selection, build one
// undoable step, run it), which is why they sit together rather than spreading
// across the workspace and the composition root.
//
// This is not a general command service. Editing a specific thing belongs to the
// mechanism that owns it; what belongs here is only "the selection, as a group".
class SelectionActions
{
public:
    SelectionActions(WorldDocument& world, SelectionService& selection, const ViewportLayout& views,
                     CommandStack& commands, MeshEditService& meshEdit, PendingBridgeEdit& bridgeEdit,
                     std::function<IMeshEditTarget*()> editTarget,
                     std::function<void(std::vector<EntitySnapshot>&)> duplicateRemap);

    // Baking writes a mesh asset into the project, so those verbs stay inert
    // until the composition root has an asset environment to hand over.
    void SetAssetEnvironment(RuntimeAssets& assets, std::string contentRoot,
                             LoggingProvider& logging);

    // Independent copies in place (Ctrl+D), or copies SHARING the source mesh
    // (Alt+D): editing any instance edits them all, and baking them shares one
    // asset. Both select the copies, as one undoable step.
    void Duplicate(bool asInstance);

    // Copies displaced by `offset`, as one undoable step. The copies end up
    // selected, so repeated calls chain placements.
    void DuplicateWithOffset(Vec3d offset);

    // Records a drag-committed duplicate as the repeatable action, and replays
    // it (Ctrl+R). No-op until something records itself.
    void RecordRepeatableDuplicate(Vec3d offset);
    void RepeatLast();

    // Breaks every selected instanced brush out of its group, each taking its own
    // copy of the live shared mesh, as one undoable step.
    void MakeUnique();

    // Joins the selected brushes into the primary one (faces rebased, texture
    // placement preserved, sources destroyed), as one undoable step.
    void Merge();

    // Splits the selected faces (one brush) into a new brush entity, as one
    // undoable step; the source keeps at least one face.
    void SeparateFaces();

    // Makes the primary selected cutter's cuts permanent, as one undoable step
    // (MakeApplySubtractCommand).
    void ApplyCut();

    // The selection holds one zone's faces and a link may join two zones, so a
    // link is made in two steps: mark the one selected face, then link it to
    // the one selected after, as one undoable step. Refusals are logged.
    void MarkLinkFace();
    void LinkToMarkedFace();
    [[nodiscard]] bool CanMarkLinkFace() const;
    [[nodiscard]] bool CanLinkToMarkedFace() const;

    // Bridges two selected edge paths. Across two brushes this stages a preview
    // to tune before it commits; within one brush it is an immediate mesh edit.
    void Bridge(int segments);

    // Replaces each selected brush with a placed static mesh, writing the asset
    // into the project's first content root. Reversible: RevertBaked restores the
    // source brush the level file kept.
    void Bake();
    void RevertBaked();

    // Gives every selected brush each component it lacks of those named by
    // scene key, at its defaults, as one undoable step: a brush made a trigger
    // volume is given "volume", "volume_sensor" and "responses" at once.
    void AddComponentsToBrushes(std::span<const std::string_view> components);

    [[nodiscard]] bool HasBakedSelection() const;
    [[nodiscard]] bool HasInstancedSelection() const;
    [[nodiscard]] bool HasCutterSelected() const;

    // The first selected entity's brush geometry (live or dormant) with its
    // modifier stack flattened in, for the shell's glTF export, so the file
    // holds what the viewport shows. Null when nothing selected resolves to a
    // mesh; the caller owns presenting the file dialog. The pointer is valid
    // until the next call.
    [[nodiscard]] const BrushMesh* SelectedExportMesh() const;

private:
    // The selected entities that resolve to a brush, snapshotted before any
    // command runs: executing one must not invalidate the span being walked.
    [[nodiscard]] std::vector<EntityId> SelectedBrushEntities() const;
    void ExecuteAsOneStep(std::vector<std::unique_ptr<struct ICommand>> commands);
    // The face the selection is, when it is exactly one face of a brush in a zone.
    struct ZoneFaceRef
    {
        ZoneId Zone;
        PersistentEntityId Brush;
        std::uint32_t Face = 0;

        bool operator==(const ZoneFaceRef&) const = default;
    };
    [[nodiscard]] std::optional<ZoneFaceRef> SelectedLinkFace() const;
    // Where the active view looks, which sets the top of an opening on a floor or
    // ceiling; nothing without an active view, so the top follows the longest edge.
    [[nodiscard]] std::optional<Vec3d> ActiveViewDirection() const;
    // Whether copying `sources` is refused, saying why.
    [[nodiscard]] bool RefusesCopying(const EditorScene& scene, std::span<const EntityId> sources) const;

    WorldDocument& World;
    SelectionService& Selection;
    const ViewportLayout& Views;
    CommandStack& Commands;
    MeshEditService& MeshEdit;
    PendingBridgeEdit& BridgeEdit;
    std::function<IMeshEditTarget*()> EditTargetResolver;
    std::function<void(std::vector<EntitySnapshot>&)> DuplicateRemap;

    RuntimeAssets* Assets = nullptr;
    std::string ContentRoot;
    LoggingProvider* Logging = nullptr;

    // The last repeatable action, recorded by the action itself. Today that is a
    // duplicate-with-offset from the gizmo's Shift-drag.
    std::function<void()> LastRepeatable;

    struct MarkedFace
    {
        ZoneFaceRef Face;
        std::optional<Vec3d> ViewDirection;
    };
    std::optional<MarkedFace> MarkedLinkFace;

    // The flattened mesh SelectedExportMesh hands out, owned here because the
    // evaluated result is not one stored mesh.
    mutable BrushMesh ExportScratch;
};
