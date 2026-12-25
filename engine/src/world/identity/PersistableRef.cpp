#include <world/identity/PersistableRef.h>

#include <ecs/EntityText.h>
#include <ecs/World.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>
#include <world/serialization/SceneSerializationContext.h>

#include <algorithm>
#include <string>

PersistableRef MakePersistableRef(World& world, EntityId entity)
{
    return PersistableRef{ .Entity = entity, .Target = EnsurePersistentId(world, entity) };
}

PersistableRef PersistableRefOf(const World& world, EntityId entity)
{
    PersistableRef ref{ .Entity = entity, .Target = {} };
    if (world.IsAlive(entity) && world.IsRegistered<PersistentIdComponent>())
        if (const PersistentIdComponent* identity = world.TryGet<PersistentIdComponent>(entity))
            ref.Target = identity->Id;
    return ref;
}

FoundEntity FindEntity(const World& world, PersistentEntityId id)
{
    if (!id.IsValid())
        return {};
    const PersistentEntityIndex* index = world.TryGetResource<PersistentEntityIndex>();
    if (index == nullptr)
        return FoundEntity{ .Presence = EntityPresence::Away };
    if (const EntityId entity = index->TryResolve(id); world.IsAlive(entity))
        return FoundEntity{ .Presence = EntityPresence::Here, .Entity = entity };
    return FoundEntity{ .Presence = index->HasEnded(id) ? EntityPresence::Ended : EntityPresence::Away };
}

FoundEntity FindEntity(const World& world, const PersistableRef& ref)
{
    if (world.IsAlive(ref.Entity))
        return FoundEntity{ .Presence = EntityPresence::Here, .Entity = ref.Entity };
    if (ref.Target.IsValid() || !ref.Entity.IsValid())
        return FindEntity(world, ref.Target);
    return FoundEntity{ .Presence = EntityPresence::Ended };
}

EntityId ResolvePersistableRef(const World& world, const PersistableRef& ref)
{
    return FindEntity(world, ref).Entity;
}

void RefreshPersistableRef(const World& world, PersistableRef& ref)
{
    ref.Entity = ResolvePersistableRef(world, ref);
}

std::string EntityNameForLog(const World& world, EntityId entity)
{
    if (const PersistentEntityId id = PersistableRefOf(world, entity).Target; id.IsValid())
        return PersistentEntityIdToString(id);
    std::string name;
    AppendEntityText(name, entity);
    return name;
}

bool SceneFieldCodec<PersistableRef>::Save(IWriteArchive& archive, std::string_view key, const PersistableRef& value,
                                           SceneSerializationContext&)
{
    const std::string text = value.Target.IsValid() ? PersistentEntityIdToString(value.Target) : std::string{};
    archive.Field(key, std::string_view(text));
    return archive.Ok();
}

bool SceneFieldCodec<PersistableRef>::Load(IReadArchive& archive, std::string_view key, PersistableRef& value,
                                           SceneSerializationContext& context)
{
    std::string text;
    archive.Field(key, text);
    if (!archive.Ok())
        return false;
    value = PersistableRef{};
    if (text.empty())
        return true;
    const auto parsed = PersistentEntityIdFromString(text);
    if (!parsed)
    {
        archive.MarkInvalidField(key);
        return false;
    }
    value.Target = *parsed;
    const std::span<const PackageMember> members = context.PackageMembers;
    const auto member = std::ranges::lower_bound(members, value.Target, {}, &PackageMember::Authored);
    if (member != members.end() && member->Authored == value.Target)
    {
        value.Entity = member->Entity;
        value.Target = member->Carried;
    }
    return true;
}
