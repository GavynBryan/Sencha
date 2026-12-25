#include <logic/graph/LogicGraphProgress.h>

#include <ecs/World.h>
#include <logic/graph/LogicGraph.h>

#include <utility>

LogicGraphProgress& LogicGraphProgressOf(World& world)
{
    return world.EnsureResource<LogicGraphProgress>();
}

std::optional<JsonValue> SavedLogicGraphProgress(const World& world, EntityId entity)
{
    const LogicGraphProgress* progress = world.TryGetResource<LogicGraphProgress>();
    if (progress == nullptr)
        return std::nullopt;
    if (const auto loaded = progress->Loaded.find(entity); loaded != progress->Loaded.end())
        return loaded->second.IsEmpty() ? std::nullopt : std::optional(SavedFormOfSnapshot(loaded->second, world));
    const auto running = progress->Running.find(entity);
    if (running == progress->Running.end())
        return std::nullopt;
    const LogicGraphSnapshot snapshot = SnapshotOf(*running->second, progress->Tick, world, *progress->Verbs);
    return snapshot.IsEmpty() ? std::nullopt : std::optional(SavedFormOfSnapshot(snapshot, world));
}

void ForgetLogicGraphProgress(World& world, EntityId entity)
{
    LogicGraphProgress* progress = world.TryGetResource<LogicGraphProgress>();
    if (progress == nullptr || (!progress->Running.contains(entity) && !progress->Loaded.contains(entity)))
        return;
    progress->Loaded.insert_or_assign(entity, LogicGraphSnapshot{});
    ++LogicGraphPlacementsOf(world).Changes;
}

bool LoadLogicGraphProgress(World& world, EntityId entity, const JsonValue& saved)
{
    LogicGraphProgress& progress = LogicGraphProgressOf(world);
    std::optional<LogicGraphSnapshot> snapshot = SnapshotFromSavedForm(saved, progress.Recalled, world);
    if (!snapshot)
        return false;
    progress.Loaded.insert_or_assign(entity, std::move(*snapshot));
    ++LogicGraphPlacementsOf(world).Changes;
    return true;
}
