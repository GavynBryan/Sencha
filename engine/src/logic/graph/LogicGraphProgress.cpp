#include <logic/graph/LogicGraphProgress.h>

#include <ecs/World.h>

#include <utility>

LogicGraphProgress& LogicGraphProgressOf(World& world)
{
    LogicGraphProgress* progress = world.TryGetResource<LogicGraphProgress>();
    return progress != nullptr ? *progress : world.AddResource<LogicGraphProgress>();
}

std::optional<JsonValue> SavedLogicGraphProgress(const World& world, EntityId entity)
{
    const LogicGraphProgress* progress = world.TryGetResource<LogicGraphProgress>();
    if (progress == nullptr)
        return std::nullopt;
    if (const auto loaded = progress->Loaded.find(entity); loaded != progress->Loaded.end())
        return SavedFormOfSnapshot(loaded->second, world);
    const auto running = progress->Running.find(entity);
    if (running == progress->Running.end())
        return std::nullopt;
    const LogicGraphSnapshot snapshot = SnapshotOf(*running->second, progress->Tick, world);
    return snapshot.IsEmpty() ? std::nullopt : std::optional(SavedFormOfSnapshot(snapshot, world));
}

bool LoadLogicGraphProgress(World& world, EntityId entity, const JsonValue& saved)
{
    LogicGraphProgress& progress = LogicGraphProgressOf(world);
    std::optional<LogicGraphSnapshot> snapshot = SnapshotFromSavedForm(saved, progress.Recalled, world);
    if (!snapshot)
        return false;
    progress.Loaded.insert_or_assign(entity, std::move(*snapshot));
    return true;
}
