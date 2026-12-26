#include "EditorEntityRecipe.h"

#include "document/WorldDockAuthoring.h"
#include "document/EditorScene.h"
#include "document/EntityBranches.h"
#include "document/EntityNameComponent.h"
#include "document/WorldDocument.h"

#include <core/serialization/JsonArchive.h>
#include <world/serialization/SceneSerializer.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <optional>
#include <cmath>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include "document/DocumentSerialization.h"

namespace
{

Quatf RotationFromLocalZ(Vec3d normal)
{
    if (normal.SqrMagnitude() <= 1e-8f)
        return Quatf::Identity();
    const Vec3d from = -Vec3d::Forward();
    const Vec3d to = normal.Normalized();
    const float dot = std::clamp(from.Dot(to), -1.0f, 1.0f);
    if (dot > 1.0f - 1e-6f)
        return Quatf::Identity();
    if (dot < -1.0f + 1e-6f)
        return Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265358979323846f);
    const Vec3d axis = from.Cross(to);
    return Quatf{ axis.X, axis.Y, axis.Z, 1.0f + dot }.Normalized();
}

template <typename Component>
void AppendComponent(EntitySnapshot& snapshot, Registry& registry, EntityId entity,
                     LoggingProvider& logging)
{
    for (const auto& serializer : EditorSceneSerializers().Entries())
    {
        if (serializer->TypeId() != ResolveComponentTypeId<Component>())
            continue;
        SceneSerializationContext context(logging);
        JsonWriteArchive archive;
        if (!serializer->Save(archive, entity, registry.Components, context) || !archive.Ok())
            return;
        snapshot.Components.AsObject().emplace_back(
            std::string(serializer->JsonKey()), archive.TakeValue());
        return;
    }
}

template <typename... Carried>
EntitySnapshot BuildSnapshot(WorldDocument& world, LocalTransform transform,
                             const Carried&... carried)
{
    Registry registry;
    registry.Components.RegisterComponent<LocalTransform>();
    registry.Components.RegisterComponent<WorldTransform>();
    (registry.Components.RegisterComponent<Carried>(), ...);
    const EntityId entity = registry.Components.CreateEntity();
    registry.Components.AddComponent(entity, transform);
    registry.Components.AddComponent(entity, WorldTransform{ transform.Value });
    (registry.Components.AddComponent(entity, carried), ...);

    EntitySnapshot snapshot;
    snapshot.Components = JsonValue{ JsonValue::Object{} };
    AppendComponent<LocalTransform>(snapshot, registry, entity, world.Logging());
    (AppendComponent<Carried>(snapshot, registry, entity, world.Logging()), ...);
    return snapshot;
}

template <typename... Carried>
EntitySnapshot BuildSnapshot(WorldDocument& world, const Carried&... carried)
{
    Registry registry;
    (registry.Components.RegisterComponent<Carried>(), ...);
    const EntityId entity = registry.Components.CreateEntity();
    (registry.Components.AddComponent(entity, carried), ...);

    EntitySnapshot snapshot;
    snapshot.Components = JsonValue{ JsonValue::Object{} };
    (AppendComponent<Carried>(snapshot, registry, entity, world.Logging()), ...);
    return snapshot;
}

ZoneId ResolveOtherSide(const WorldPartitionManifest& manifest, ZoneId active,
                        Vec3d point, Vec3d normal)
{
    const Vec3d sample = point + normal.Normalized() * 1.0f;
    const std::vector<ZoneId> candidates =
        WorldDockZoneCandidates(manifest, sample, active);
    return candidates.size() == 1 ? candidates.front() : ZoneId{};
}

JsonValue* MutableFind(JsonValue& object, std::string_view key)
{
    if (!object.IsObject())
        return nullptr;
    for (auto& [name, value] : object.AsObject())
        if (name == key)
            return &value;
    return nullptr;
}

} // namespace

void RemapWorldConnectionDuplicateSnapshots(
    WorldDocument& world, std::vector<EntitySnapshot>& snapshots,
    std::span<const CopiedIdentity> copied)
{
    std::unordered_map<std::string, std::string> dockIds;
    std::unordered_map<std::string, std::string> linkIds;
    std::unordered_set<uint64_t> mintedIds;

    const auto remapIdentity = [&](EntitySnapshot& snapshot, std::string_view component,
                                   auto mint, auto stringify, auto& remaps)
    {
        JsonValue* value = MutableFind(snapshot.Components, component);
        JsonValue* id = value != nullptr ? MutableFind(*value, "id") : nullptr;
        if (id == nullptr || !id->IsString())
            return;
        const std::string before = id->AsString();
        auto next = (world.*mint)();
        while (!mintedIds.insert(next.Value).second)
            next = (world.*mint)();
        const std::string after = stringify(next);
        *id = JsonValue{ after };
        remaps.emplace(before, after);
    };

    for (EntitySnapshot& snapshot : snapshots)
    {
        remapIdentity(snapshot, "World Dock", &WorldDocument::MintDockId,
                      DockIdToString, dockIds);
        remapIdentity(snapshot, "World Link", &WorldDocument::MintLinkId,
                      LinkIdToString, linkIds);
    }

    for (EntitySnapshot& snapshot : snapshots)
    {
        JsonValue* binding = MutableFind(snapshot.Components, "Dock Gate Binding");
        JsonValue* dock = binding != nullptr ? MutableFind(*binding, "dock") : nullptr;
        if (dock == nullptr || !dock->IsString())
            continue;
        const auto it = dockIds.find(dock->AsString());
        if (it != dockIds.end())
            *dock = JsonValue{ it->second };
    }

    if (copied.empty())
        return;
    for (EntitySnapshot& snapshot : snapshots)
    {
        JsonValue* link = MutableFind(snapshot.Components, "World Link");
        if (link == nullptr)
            continue;
        for (const std::string_view end : { "endpoint_a", "endpoint_b" })
        {
            JsonValue* target = MutableFind(*link, end);
            const std::optional<PersistentEntityId> source = target != nullptr && target->IsString()
                ? PersistentEntityIdFromString(target->AsString()) : std::nullopt;
            const auto copy = source.has_value()
                ? std::ranges::find(copied, *source, &CopiedIdentity::Source) : copied.end();
            if (copy != copied.end())
                *target = JsonValue{ PersistentEntityIdToString(copy->Copy) };
        }
    }
}

std::optional<std::string> WorldConnectionCopyRefusal(const EditorScene& scene, std::span<const EntityId> sources)
{
    const World& components = scene.GetRegistry().Components;
    for (const EntityId entity : CollectBranches(scene, sources))
        if (const WorldLink* link = components.TryGet<WorldLink>(entity);
            link != nullptr && (link->EndpointA.Target.IsValid() || link->EndpointB.Target.IsValid()))
            return "a copy of a link would name its apertures a second time; use Duplicate Pair on the link";
    return std::nullopt;
}

EntitySnapshot LinkApertureSnapshot(WorldDocument& world, const Transform3f& frame, Vec2d halfExtents,
                                    PersistentEntityId identity, std::string_view name)
{
    EntitySnapshot snapshot = BuildSnapshot(world, LocalTransform{ frame }, LinkAperture{ halfExtents },
                                            EntityNameComponent{ InlineString<64>(name) });
    SetSnapshotIdentity(snapshot, identity);
    return snapshot;
}

EntitySnapshot WorldLinkSnapshot(WorldDocument& world, const WorldLink& link, PersistentEntityId identity,
                                 std::string_view name)
{
    EntitySnapshot snapshot = BuildSnapshot(world, link, EntityNameComponent{ InlineString<64>(name) });
    SetSnapshotIdentity(snapshot, identity);
    return snapshot;
}

bool EditorEntityRecipeRegistry::Register(std::string name,
                                          std::unique_ptr<IEditorEntityRecipe> recipe)
{
    if (name.empty() || recipe == nullptr || Recipes.contains(name))
        return false;
    Recipes.emplace(std::move(name), std::move(recipe));
    return true;
}

const IEditorEntityRecipe* EditorEntityRecipeRegistry::Find(std::string_view name) const
{
    const auto it = Recipes.find(std::string(name));
    return it == Recipes.end() ? nullptr : it->second.get();
}

EntitySnapshot WorldDockRecipe::Build(const EditorCreateContext& context) const
{
    if (context.World == nullptr || !context.ActiveZone.IsValid())
        return {};
    Vec3d normal = context.PlacementNormal;
    if (normal.SqrMagnitude() <= 1e-8f)
        normal = -Vec3d::Forward();
    normal = normal.Normalized();

    WorldDock dock;
    dock.Id = context.World->MintDockId();
    dock.ZoneA = context.ActiveZone;
    dock.ZoneB = ResolveOtherSide(context.World->Manifest(), context.ActiveZone,
                                  context.PlacementPoint, normal);
    LocalTransform transform;
    transform.Value.Position = context.PlacementPoint;
    transform.Value.Rotation = RotationFromLocalZ(normal);
    return BuildSnapshot(*context.World, transform, dock);
}

EntitySnapshot WorldLinkRecipe::Build(const EditorCreateContext& context) const
{
    if (context.World == nullptr || !context.ActiveZone.IsValid()
        || !ZoneB.IsValid() || context.ActiveZone == ZoneB)
        return {};
    WorldLink link;
    link.Id = context.World->MintLinkId();
    link.ZoneA = context.ActiveZone;
    link.ZoneB = ZoneB;
    link.Directions = Directions;
    return BuildSnapshot(*context.World, link);
}
