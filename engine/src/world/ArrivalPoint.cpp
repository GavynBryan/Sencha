#include <world/ArrivalPoint.h>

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

    [[nodiscard]] ArrivalPointPlace PlaceOf(const World& world, EntityId entity)
    {
        const Transform3f place = ComposeWorldTransform(world, entity);
        ArrivalPointPlace point{ .Entity = entity };
        point.Place.Position = place.Position;
        point.Place.Rotation = place.Rotation;
        return point;
    }

    [[nodiscard]] bool IsArrivalPoint(const World& world, EntityId entity)
    {
        return world.IsAlive(entity) && world.HasComponent<ArrivalPoint>(entity);
    }
}

std::optional<ArrivalPointPlace> FindArrivalPoint(const World& world, std::string_view name)
{
    if (name.empty() || !world.IsRegistered<ArrivalPoint>())
        return std::nullopt;
    EntityId found;
    world.ForEachComponent<ArrivalPoint>([&](EntityId entity, const ArrivalPoint& point) {
        if (point.Name.View() == name && (!found.IsValid() || OrderOf(world, entity) < OrderOf(world, found)))
            found = entity;
    });
    if (!found.IsValid())
        return std::nullopt;
    return PlaceOf(world, found);
}

std::optional<ArrivalPointPlace> FindArrivalPoint(const World& world, PersistentEntityId id)
{
    const PersistentEntityIndex* index = world.TryGetResource<PersistentEntityIndex>();
    if (!id.IsValid() || index == nullptr || !world.IsRegistered<ArrivalPoint>())
        return std::nullopt;
    const EntityId entity = index->TryResolve(id);
    return IsArrivalPoint(world, entity) ? std::optional<ArrivalPointPlace>(PlaceOf(world, entity)) : std::nullopt;
}

std::optional<ArrivalPointPlace> FindArrivalPointOf(const World& world, EntityId entity)
{
    if (!world.IsRegistered<ArrivalPoint>() || !world.IsAlive(entity))
        return std::nullopt;
    if (IsArrivalPoint(world, entity))
        return PlaceOf(world, entity);
    const SceneInstance* instance = world.IsRegistered<SceneInstance>() ? world.TryGet<SceneInstance>(entity) : nullptr;
    const SceneInstanceIndex* groups = world.TryGetResource<SceneInstanceIndex>();
    if (instance == nullptr || groups == nullptr)
        return std::nullopt;
    EntityId found;
    for (const EntityId member : groups->Entities(instance->Id))
        if (IsArrivalPoint(world, member))
        {
            if (found.IsValid())
                return std::nullopt;
            found = member;
        }
    return found.IsValid() ? std::optional<ArrivalPointPlace>(PlaceOf(world, found)) : std::nullopt;
}
