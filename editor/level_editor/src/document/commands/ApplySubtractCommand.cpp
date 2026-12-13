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

#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    // `entity`'s record replaced by its pieces cut as `cut` holds them, flat,
    // with an empty stack; detached first when its record is shared.
    void Bake(EntityId entity, const BrushEvaluated& cut, EditorScene& scene, EditorDocument& document,
              std::vector<std::unique_ptr<ICommand>>& commands)
    {
        if (std::unique_ptr<ICommand> detach = MakeDetachSharedBrushCommand(scene, document, entity))
            commands.push_back(std::move(detach));
        commands.push_back(MakeSetBrushRecordCommand(entity, *scene.TryGetBrushRecord(entity),
                                                     BrushRecord{ FlattenBrushPieces(cut), {} }, scene, document));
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
    for (std::size_t i = 0; i < targets.size(); ++i)
        Bake(targets[i], cuts[i], scene, document, commands);
    if (passage)
    {
        Bake(cutter, *opened, scene, document, commands);
        commands.push_back(std::make_unique<SelectCommand>(
            selection, SelectableRef::EntitySelection(scene.GetRegistry().Id, cutter)));
        return std::make_unique<CompositeCommand>(std::move(commands));
    }

    std::vector<EntityId> branch;
    scene.CollectSubtree(cutter, branch);
    std::vector<EntityId> children;
    for (EntityId entity : branch)
        if (scene.GetParent(entity) == cutter)
            children.push_back(entity);
    if (!children.empty())
        commands.push_back(std::make_unique<ReparentEntitiesCommand>(children, scene.GetParent(cutter),
                                                                     ReparentTransformRule::KeepWorld, scene,
                                                                     document));
    commands.push_back(std::make_unique<DeleteEntityCommand>(cutter, scene, document));
    return std::make_unique<CompositeCommand>(std::move(commands));
}
