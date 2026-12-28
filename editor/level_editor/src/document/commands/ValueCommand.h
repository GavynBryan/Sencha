#pragma once

#include "commands/ICommand.h"
#include "document/EditorDocument.h" // EditorScene + EditorDocument

#include <ecs/EntityId.h>

#include <functional>
#include <memory>
#include <utility>

//=============================================================================
// ValueCommand<T> — a generic "set a value, undoably" command. Stores the
// before/after value and a bound setter; Execute applies After + marks the doc
// dirty, Undo restores Before. The setter captures the scene + how to write T,
// so the command is value-only. Replaces the per-type before/after boilerplate
// commands (transform move, brush-mesh edit, ...).
//=============================================================================

template <typename T>
class ValueCommand : public ICommand
{
public:
    ValueCommand(T before, T after, std::function<void(const T&)> apply, EditorDocument& document)
        : Before(std::move(before))
        , After(std::move(after))
        , Apply(std::move(apply))
        , Document(document)
    {
    }

    void Execute() override
    {
        Apply(After);
        Document.MarkDirty();
    }

    void Undo() override
    {
        Apply(Before);
        Document.MarkDirty();
    }

private:
    T                             Before;
    T                             After;
    std::function<void(const T&)> Apply;
    EditorDocument&                Document;
};

// Replaces a brush's modifier stack wholesale (the wrapper for every stack edit:
// add, remove, reorder, enable, parameter change). Separate from the mesh
// command so a stack edit can never clobber a mesh edit made in between.
[[nodiscard]] inline std::unique_ptr<ICommand> MakeEditBrushModifiersCommand(
    EntityId entity, BrushModifierStack before, BrushModifierStack after,
    EditorScene& scene, EditorDocument& document)
{
    return std::make_unique<ValueCommand<BrushModifierStack>>(
        std::move(before), std::move(after),
        [&scene, entity](const BrushModifierStack& stack) { scene.SetBrushModifiers(entity, stack); },
        document);
}

// Replaces a brush's mesh wholesale (the general wrapper for every mesh-edit verb).
[[nodiscard]] inline std::unique_ptr<ICommand> MakeEditBrushMeshCommand(
    EntityId entity, BrushMesh before, BrushMesh after, EditorScene& scene, EditorDocument& document)
{
    return std::make_unique<ValueCommand<BrushMesh>>(
        std::move(before), std::move(after),
        [&scene, entity](const BrushMesh& mesh) { scene.SetBrushMesh(entity, mesh); }, document);
}

// Replaces a brush's whole record, mesh and stack together, in one revision.
[[nodiscard]] inline std::unique_ptr<ICommand> MakeSetBrushRecordCommand(
    EntityId entity, BrushRecord before, BrushRecord after, EditorScene& scene, EditorDocument& document)
{
    return std::make_unique<ValueCommand<BrushRecord>>(
        std::move(before), std::move(after),
        [&scene, entity](const BrushRecord& record) { scene.SetBrushRecord(entity, record); }, document);
}

[[nodiscard]] inline std::unique_ptr<ICommand> MakeSetPresentationCommand(
    PresentationSettingsLayer before, PresentationSettingsLayer after, EditorDocument& document)
{
    return std::make_unique<ValueCommand<PresentationSettingsLayer>>(
        std::move(before), std::move(after),
        [&document](const PresentationSettingsLayer& layer) { document.SetPresentation(layer); }, document);
}

[[nodiscard]] inline std::unique_ptr<ICommand> MakeSetEnvelopeCommand(SceneEnvelope after, EditorDocument& document)
{
    return std::make_unique<ValueCommand<SceneEnvelope>>(
        document.GetEnvelope(), std::move(after),
        [&document](const SceneEnvelope& envelope) { document.SetEnvelope(envelope); }, document);
}

[[nodiscard]] inline std::unique_ptr<ICommand> MakeSetCleanupGroupsCommand(CleanupGroups before, CleanupGroups after,
                                                                           EditorDocument& document)
{
    return std::make_unique<ValueCommand<CleanupGroups>>(
        std::move(before), std::move(after),
        [&document](const CleanupGroups& groups) { document.SetCleanupGroups(groups); }, document);
}
