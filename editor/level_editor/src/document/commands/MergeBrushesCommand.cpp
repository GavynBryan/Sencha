#include "MergeBrushesCommand.h"
#include "brush/BrushWorkCounters.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "brush/BrushEvaluation.h"
#include "brush/BrushOps.h"
#include "brush/BrushValidation.h"
#include "selection/SelectionService.h"

#include <cstdint>
#include <utility>

namespace
{
// Appends every evaluated piece of `entity` onto `target` in the target's frame.
void AppendEvaluated(BrushMesh& target, const Transform3f& targetTransform,
                     const EditorScene& scene, EntityId entity)
{
    ++BrushWorkCounters::Frame().MergeFlattens;
    const BrushEvaluated* evaluated = scene.TryGetBrushPieces(entity, BrushEvaluationPolicy::Cook());
    const Transform3f* world = scene.TryGetWorldTransform(entity);
    if (evaluated == nullptr || world == nullptr)
        return;
    for (const BrushPiece& piece : evaluated->Pieces)
        BrushOps::AppendRebased(target, targetTransform, *piece.Mesh,
                                PieceWorldTransform(*world, piece));
}
}

MergeBrushesCommand::MergeBrushesCommand(EntityId target, std::span<const EntityId> sources,
                                         EditorScene& scene, EditorDocument& document,
                                         SelectionService& selection)
    : Scene(scene)
    , Document(document)
    , Selection(selection)
    , Target(scene, target)
{
    for (const EntityId source : sources)
        Sources.emplace_back(scene, source);
}

void MergeBrushesCommand::Execute()
{
    const EntityId target = Target.Live();
    if (!Scene.HasEntity(target))
        return;
    // Capture once (redo reuses): the target's before-mesh, the merged result,
    // and a full snapshot of each source for undo restoration.
    if (!Captured)
    {
        TargetBefore = *Scene.TryGetBrushRecord(target);
        const Transform3f targetTransform = *Scene.TryGetWorldTransform(target);

        Merged = BrushMesh{};
        AppendEvaluated(Merged, targetTransform, Scene, target);
        SourceSnapshots.reserve(Sources.size());
        for (const EntityByIdentity& source : Sources)
        {
            SourceSnapshots.push_back(Document.CaptureEntity(source.Live()));
            AppendEvaluated(Merged, targetTransform, Scene, source.Live());
        }
        BrushValidateAndRepair(Merged);
        Captured = true;
    }

    Scene.SetBrushRecord(target, BrushRecord{ Merged, {} });
    for (const EntityByIdentity& source : Sources)
        Scene.DestroyEntity(source.Live());

    Selection.SetSelection({ SelectableRef::EntitySelection(Scene.GetRegistry().Id, target) });
    Document.MarkDirty();
}

void MergeBrushesCommand::Undo()
{
    const EntityId target = Target.Live();
    Scene.SetBrushRecord(target, TargetBefore);
    // Restoration makes new handles, so the captured selection would point at
    // dead ones: select the restored set (target + sources) instead.
    std::vector<SelectableRef> restored;
    restored.push_back(SelectableRef::EntitySelection(Scene.GetRegistry().Id, target));
    for (const EntitySnapshot& snapshot : SourceSnapshots)
    {
        const EntityId source = Document.RestoreEntity(snapshot);
        restored.push_back(SelectableRef::EntitySelection(Scene.GetRegistry().Id, source));
    }
    Selection.SetSelection(std::move(restored));
    Document.MarkDirty();
}

std::unique_ptr<ICommand> MakeMergeBrushesCommand(EntityId target,
                                                  std::span<const EntityId> sources,
                                                  EditorScene& scene, EditorDocument& document,
                                                  SelectionService& selection)
{
    if (scene.TryGetBrushMesh(target) == nullptr || scene.TryGetWorldTransform(target) == nullptr)
        return nullptr;

    std::vector<EntityId> valid;
    for (EntityId source : sources)
        if (source != target && scene.TryGetBrushMesh(source) != nullptr
            && scene.TryGetWorldTransform(source) != nullptr)
            valid.push_back(source);
    if (valid.empty())
        return nullptr;

    return std::make_unique<MergeBrushesCommand>(target, valid, scene, document, selection);
}
