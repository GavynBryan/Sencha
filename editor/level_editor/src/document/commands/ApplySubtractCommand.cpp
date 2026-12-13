#include "ApplySubtractCommand.h"

#include "commands/CompositeCommand.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/DeleteEntityCommand.h"
#include "document/commands/DetachSharedBrushCommand.h"
#include "document/commands/ReparentEntitiesCommand.h"
#include "document/commands/ValueCommand.h"
#include "selection/SelectableRef.h"
#include "selection/SelectionService.h"
#include "selection/commands/SelectCommand.h"

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    // `entity`'s record replaced by `flat`, its pieces as cut, with an empty
    // stack; detached first when its record is shared.
    void Bake(EntityId entity, BrushMesh flat, EditorScene& scene, EditorDocument& document,
              std::vector<std::unique_ptr<ICommand>>& commands)
    {
        if (std::unique_ptr<ICommand> detach = MakeDetachSharedBrushCommand(scene, document, entity))
            commands.push_back(std::move(detach));
        commands.push_back(MakeSetBrushRecordCommand(entity, *scene.TryGetBrushRecord(entity),
                                                     BrushRecord{ std::move(flat), {} }, scene, document));
    }

    // Deletes `doomed`, keeping every child that is not doomed itself: it moves
    // to the nearest parent left, where it stands.
    void DeleteKeepingChildren(std::vector<EntityId> doomed, EditorScene& scene, EditorDocument& document,
                               std::vector<std::unique_ptr<ICommand>>& commands)
    {
        const auto isDoomed = [&](EntityId entity) { return std::ranges::find(doomed, entity) != doomed.end(); };
        for (EntityId entity : doomed)
        {
            std::vector<EntityId> children = scene.ChildrenOf(entity);
            std::erase_if(children, isDoomed);
            if (children.empty())
                continue;
            EntityId parent = scene.GetParent(entity);
            while (isDoomed(parent))
                parent = scene.GetParent(parent);
            commands.push_back(std::make_unique<ReparentEntitiesCommand>(children, parent,
                                                                         ReparentTransformRule::KeepWorld, scene,
                                                                         document));
        }
        // Leaf-up, so undo brings a parent back before the child restored under it.
        const auto depth = [&](EntityId entity) {
            return std::ranges::count_if(doomed, [&](EntityId other) { return scene.IsAncestorOf(other, entity); });
        };
        std::ranges::stable_sort(doomed, std::ranges::greater{}, depth);
        for (EntityId entity : doomed)
            commands.push_back(std::make_unique<DeleteEntityCommand>(entity, scene, document));
    }
}

std::unique_ptr<ICommand> MakeApplySubtractCommand(EntityId cutter, EditorScene& scene, EditorDocument& document,
                                                   SelectionService& selection)
{
    if (!scene.IsCutter(cutter))
        return nullptr;
    const BrushEvaluationPolicy policy = BrushEvaluationPolicy::Cook();
    const BrushRecord* own = scene.TryGetBrushRecord(cutter);
    const bool passage = own != nullptr && own->FacesInward;

    // Every brush this cutter alone cuts or opens. A passage leaves other
    // cutters to keep opening what they open.
    std::vector<EntityId> targets;
    std::vector<BrushEvaluated> cuts;
    const std::array<EntityId, 1> alone{ cutter };
    for (EntityId entity : scene.GetAllEntities())
    {
        if (entity == cutter || scene.TryGetBrush(entity) == nullptr || (passage && scene.IsCutter(entity)))
            continue;
        if (std::optional<BrushEvaluated> cut = scene.Cuts().CutBy(scene, entity, alone, policy))
        {
            targets.push_back(entity);
            cuts.push_back(std::move(*cut));
        }
    }
    if (targets.empty())
        return nullptr;
    std::optional<BrushEvaluated> opened;
    if (passage)
    {
        opened = scene.Cuts().CutBy(scene, cutter, targets, policy);
        if (!opened.has_value())
            return nullptr;
    }

    std::vector<std::unique_ptr<ICommand>> commands;
    commands.push_back(std::make_unique<SelectCommand>(selection, SelectableRef{}));
    std::vector<EntityId> doomed;
    for (std::size_t i = 0; i < targets.size(); ++i)
    {
        BrushMesh flat = FlattenBrushPieces(cuts[i]);
        if (flat.Faces.empty() && !document.IsInherited(targets[i]))
            doomed.push_back(targets[i]);
        else
            Bake(targets[i], std::move(flat), scene, document, commands);
    }
    if (passage)
    {
        Bake(cutter, FlattenBrushPieces(*opened), scene, document, commands);
        DeleteKeepingChildren(std::move(doomed), scene, document, commands);
        commands.push_back(std::make_unique<SelectCommand>(
            selection, SelectableRef::EntitySelection(scene.GetRegistry().Id, cutter)));
        return std::make_unique<CompositeCommand>(std::move(commands));
    }

    doomed.push_back(cutter);
    DeleteKeepingChildren(std::move(doomed), scene, document, commands);
    return std::make_unique<CompositeCommand>(std::move(commands));
}
