#include "MoveEntitiesToZoneCommand.h"

#include "document/BrushComponents.h"
#include "document/EditorDocument.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"

#include "commands/CompositeCommand.h"
#include "selection/SelectableRef.h"
#include "selection/commands/SelectCommand.h"

#include <core/logging/LoggingProvider.h>
#include <zone/WorldPartitionIds.h>

#include <utility>

MoveEntitiesToZoneCommand::MoveEntitiesToZoneCommand(std::span<const EntityId> entities,
                                                     EditorDocument& source,
                                                     EditorDocument& target)
    : Source(source)
    , Target(target)
{
    for (const EntityId entity : entities)
        Ids.push_back(source.GetScene().PersistentIdOf(entity));
}

void MoveEntitiesToZoneCommand::Execute()
{
    // Capture once: a snapshot carries the entity's identity, so every restore
    // is the same entity and each side finds it again by that identity.
    if (!Captured)
    {
        Snapshots.reserve(Ids.size());
        for (const PersistentEntityId id : Ids)
        {
            const EntityId entity = Source.GetScene().EntityWithPersistentId(id);
            Snapshots.push_back(Source.CaptureEntity(entity));
            const BrushCookSettings* cook =
                Source.GetScene().GetRegistry().Components.TryGetIfRegistered<BrushCookSettings>(entity);
            const CleanupGroup* group = cook != nullptr && cook->Cleanup == BrushCleanup::Group
                ? Source.FindCleanupGroup(cook->Group)
                : nullptr;
            Groups.push_back(group != nullptr ? std::optional(*group) : std::nullopt);
        }
        Captured = true;
    }

    for (const PersistentEntityId id : Ids)
        Source.GetScene().DestroyEntity(Source.GetScene().EntityWithPersistentId(id));
    TargetGroupsBefore = Target.GetCleanupGroups();
    CleanupGroups groups = TargetGroupsBefore;
    for (std::size_t i = 0; i < Snapshots.size(); ++i)
    {
        const EntityId moved = Target.RestoreEntity(Snapshots[i], /*freshMesh*/ true);
        BrushCookSettings* cook = Target.GetScene().GetRegistry().Components.TryGet<BrushCookSettings>(moved);
        if (cook != nullptr && cook->Cleanup == BrushCleanup::Group)
            cook->Group = Groups[i].has_value() ? groups.IdOfNamed(*Groups[i]) : CleanupGroupId{};
    }
    Target.SetCleanupGroups(std::move(groups));

    Source.MarkDirty();
    Target.MarkDirty();
}

void MoveEntitiesToZoneCommand::Undo()
{
    for (const PersistentEntityId id : Ids)
        Target.GetScene().DestroyEntity(Target.GetScene().EntityWithPersistentId(id));
    Target.SetCleanupGroups(TargetGroupsBefore);
    // freshMesh false re-seats the original BrushId, free again because
    // Execute's destroy released it (or still live for an instanced source,
    // which the restore then rejoins).
    for (const EntitySnapshot& snapshot : Snapshots)
        (void)Source.RestoreEntity(snapshot, /*freshMesh*/ false);

    Source.MarkDirty();
    Target.MarkDirty();
}

std::unique_ptr<ICommand> MakeMoveEntitiesToZoneCommand(std::span<const EntityId> entities,
                                                        WorldDocument& world, ZoneId target,
                                                        SelectionService& selection)
{
    auto& log = world.Logging().GetLogger<MoveEntitiesToZoneCommand>();
    if (!world.IsWorld())
    {
        log.Warn("move to zone: not in world mode");
        return nullptr;
    }
    if (target == world.FocusZone())
    {
        log.Warn("move to zone: {} is the focus zone; the entities are already there",
                 ZoneIdToString(target));
        return nullptr;
    }
    EditorDocument* targetDocument = world.ZoneDocument(target);
    if (targetDocument == nullptr)
    {
        log.Warn("move to zone: zone {} is not open; load it as context first",
                 ZoneIdToString(target));
        return nullptr;
    }
    if (entities.empty())
    {
        log.Warn("move to zone: nothing selected to move");
        return nullptr;
    }

    std::vector<PersistentEntityId> moved;
    for (const EntityId entity : entities)
        moved.push_back(world.FocusDocument().GetScene().PersistentIdOf(entity));

    std::vector<std::unique_ptr<ICommand>> commands;
    // Clear selection first: the moved entities land in a non-focus document,
    // where they cannot stay selected. Undo restores the prior selection last.
    commands.push_back(std::make_unique<SelectCommand>(selection, SelectableRef{}));
    commands.push_back(std::make_unique<MoveEntitiesToZoneCommand>(
        entities, world.FocusDocument(), *targetDocument));
    if (std::unique_ptr<ICommand> follow = MakeLinkZonesFollowCommand(world, moved, target))
        commands.push_back(std::move(follow));
    return std::make_unique<CompositeCommand>(std::move(commands));
}
