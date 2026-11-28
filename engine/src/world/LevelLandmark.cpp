#include <world/LevelLandmark.h>

#include <ecs/World.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/scene/SceneInstance.h>
#include <world/scene/SceneInstanceIndex.h>
#include <world/transform/DerivedTransform.h>

namespace
{
    [[nodiscard]] std::uint64_t OrderOf(const World& world, EntityId entity)
    {
        const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(entity);
        return id != nullptr ? id->Id.Value : ~std::uint64_t{ 0 };
    }

    [[nodiscard]] LevelLandmarkPlace PlaceOf(const World& world, EntityId entity)
    {
        const Transform3f place = ComposeWorldTransform(world, entity);
        LevelLandmarkPlace landmark{ .Entity = entity };
        landmark.Place.Position = place.Position;
        landmark.Place.Rotation = place.Rotation;
        return landmark;
    }

    [[nodiscard]] bool IsLandmark(const World& world, EntityId entity)
    {
        return world.IsAlive(entity) && world.HasComponent<LevelLandmark>(entity);
    }
}

std::optional<LevelLandmarkPlace> FindLevelLandmark(const World& world, std::string_view name)
{
    if (name.empty() || !world.IsRegistered<LevelLandmark>())
        return std::nullopt;
    EntityId found;
    world.ForEachComponent<LevelLandmark>([&](EntityId entity, const LevelLandmark& landmark) {
        if (landmark.Name.View() == name && (!found.IsValid() || OrderOf(world, entity) < OrderOf(world, found)))
            found = entity;
    });
    if (!found.IsValid())
        return std::nullopt;
    return PlaceOf(world, found);
}

std::optional<LevelLandmarkPlace> FindLevelLandmark(const World& world, PersistentEntityId id)
{
    const PersistentEntityIndex* index = world.TryGetResource<PersistentEntityIndex>();
    if (!id.IsValid() || index == nullptr || !world.IsRegistered<LevelLandmark>())
        return std::nullopt;
    const EntityId entity = index->TryResolve(id);
    return IsLandmark(world, entity) ? std::optional<LevelLandmarkPlace>(PlaceOf(world, entity)) : std::nullopt;
}

std::optional<LevelLandmarkPlace> FindLevelLandmarkOf(const World& world, EntityId entity)
{
    if (!world.IsRegistered<LevelLandmark>() || !world.IsAlive(entity))
        return std::nullopt;
    if (IsLandmark(world, entity))
        return PlaceOf(world, entity);
    const SceneInstance* instance = world.IsRegistered<SceneInstance>() ? world.TryGet<SceneInstance>(entity) : nullptr;
    const SceneInstanceIndex* groups = world.TryGetResource<SceneInstanceIndex>();
    if (instance == nullptr || groups == nullptr)
        return std::nullopt;
    EntityId found;
    for (const EntityId member : groups->Entities(instance->Id))
        if (IsLandmark(world, member))
        {
            if (found.IsValid())
                return std::nullopt;
            found = member;
        }
    return found.IsValid() ? std::optional<LevelLandmarkPlace>(PlaceOf(world, found)) : std::nullopt;
}
