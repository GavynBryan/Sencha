#pragma once

#include "meshedit/IMeshEditTarget.h"
#include "meshedit/ManipulationSink.h"
#include "document/EntitySnapshot.h"

#include <functional>
#include <utility>

class CommandStack;
class EditorDocument;
class EditorScene;
class LevelTarget;
class SelectionService;

// The one brush-backed edit backend: previews by writing the live scene and
// commits transforms through the level target's MoveEntities, meshes through
// the value-command factories (MakeEditBrushMeshCommand).
// Implements both the
// manipulator-facing ManipulationSink (preview/commit during drags) and the
// verb-facing IMeshEditTarget (resolve + make-command for MeshEditService). The
// only class in the edit path that knows EditorScene + the command stack, so
// manipulators, the session, and the verb service all stay generic.
// (docs/architecture/hardening-and-consolidation.md W5 — merged from the former
// separate BrushEditTarget.)
class BrushManipulationSink : public ManipulationSink, public IMeshEditTarget
{
public:
    BrushManipulationSink(EditorScene& scene, EditorDocument& document, CommandStack& commands,
                          LevelTarget& level, SelectionService& selection,
                          std::function<void(std::vector<EntitySnapshot>&)> duplicateRemap = {});

    // ManipulationSink
    [[nodiscard]] std::optional<Transform3f> ResolveTransform(EntityId entity) const override;
    [[nodiscard]] std::optional<MeshEditTargetMesh> ResolveMesh(EntityId entity) const override;
    [[nodiscard]] EntityId GetParent(EntityId entity) const override;
    void PreviewTransform(EntityId entity, const Transform3f& transform) override;
    void PreviewMesh(EntityId entity, const BrushMesh& mesh) override;
    void CommitTransforms(const std::vector<TransformEdit>& edits) override;
    void CommitMeshes(std::vector<MeshEdit> edits) override;
    void CommitMesh(EntityId entity, BrushMesh before, BrushMesh after) override;
    void CommitSplits(std::vector<SplitEdit> edits) override;
    void SelectElements(std::span<const SelectableRef> refs) override;
    [[nodiscard]] std::vector<EntityId> CreatePreviewDuplicates(
        std::span<const EntityId> sources) override;
    void DestroyPreviewEntities(std::span<const EntityId> entities) override;
    void CommitDuplicate(std::span<const EntityId> sources,
                         std::span<const Transform3f> transforms) override;

    // Fired after a duplicate commits, with the world offset the copies landed
    // at relative to their sources. The workspace records it so Ctrl+R can
    // repeat the duplicate-with-offset on the (by then new) selection.
    void SetDuplicateObserver(std::function<void(Vec3d offset)> observer)
    {
        DuplicateObserver = std::move(observer);
    }

    // IMeshEditTarget (verb path)
    [[nodiscard]] std::optional<MeshEditTargetMesh> Resolve(EntityId entity) const override;
    [[nodiscard]] std::unique_ptr<ICommand> MakeEditCommand(EntityId entity,
                                                            BrushMesh before,
                                                            BrushMesh after) override;

private:
    // Whether copying `sources` is refused, said once per refused selection.
    [[nodiscard]] bool RefusesCopying(std::span<const EntityId> sources);

    EditorScene& Scene;
    EditorDocument& Document;
    CommandStack& Commands;
    LevelTarget& Level;
    SelectionService& Selection;
    std::function<void(Vec3d)> DuplicateObserver;
    std::function<void(std::vector<EntitySnapshot>&)> DuplicateRemap;
    std::vector<EntityId> Refused;
};
