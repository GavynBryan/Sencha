#include <logic/EntitySlots.h>

#include <ecs/World.h>

#include <algorithm>

namespace
{
template <typename Index, typename Key>
void RemoveHolder(Index& index, const Key& key, EntityId holder)
{
    const auto listed = index.find(key);
    if (listed == index.end())
        return;
    std::vector<EntityId>& holders = listed->second;
    if (const auto found = std::ranges::find(holders, holder); found != holders.end())
    {
        *found = holders.back();
        holders.pop_back();
    }
    if (holders.empty())
        index.erase(listed);
}

template <typename Index, typename Key>
void AppendHolders(const Index& index, const Key& key, std::vector<EntityId>& out)
{
    if (const auto listed = index.find(key); listed != index.end())
        out.insert(out.end(), listed->second.begin(), listed->second.end());
}
} // namespace

void EntitySlotStore::Add(EntityId holder, EntitySlots slots)
{
    Pool.Retain(slots.List);
    for (const EntitySlot& slot : Pool.Read(slots.List))
        for (const PersistableRef& ref : slot.Entities)
        {
            if (ref.Entity.IsValid())
                ByEntity[ref.Entity].push_back(holder);
            if (ref.Target.IsValid())
                ByIdentity[ref.Target].push_back(holder);
        }
}

void EntitySlotStore::Remove(EntityId holder, EntitySlots slots)
{
    for (const EntitySlot& slot : Pool.Read(slots.List))
        for (const PersistableRef& ref : slot.Entities)
        {
            RemoveHolder(ByEntity, ref.Entity, holder);
            RemoveHolder(ByIdentity, ref.Target, holder);
        }
    Pool.Release(slots.List);
}

void EntitySlotStore::CollectHolders(EntityId entity, PersistentEntityId identity, std::vector<EntityId>& out) const
{
    AppendHolders(ByEntity, entity, out);
    AppendHolders(ByIdentity, identity, out);
}

EntitySlotStore& EntitySlotStoreOf(World& world)
{
    EntitySlotStore* store = world.TryGetResource<EntitySlotStore>();
    return store != nullptr ? *store : world.AddResource<EntitySlotStore>();
}

void ComponentTraits<EntitySlots>::OnAdd(EntitySlots& slots, World& world, EntityId holder)
{
    if (EntitySlotStore* store = world.TryGetResource<EntitySlotStore>())
        store->Add(holder, slots);
}

void ComponentTraits<EntitySlots>::OnRemove(const EntitySlots& slots, World& world, EntityId holder)
{
    if (EntitySlotStore* store = world.TryGetResource<EntitySlotStore>())
        store->Remove(holder, slots);
}

std::span<const EntitySlot> EntitySlotsOf(const World& world, EntityId holder)
{
    const EntitySlots* slots = world.IsAlive(holder) ? world.TryGetIfRegistered<EntitySlots>(holder) : nullptr;
    const EntitySlotStore* store = world.TryGetResource<EntitySlotStore>();
    return slots != nullptr && store != nullptr ? store->Lists().Read(slots->List) : std::span<const EntitySlot>{};
}

void SetEntitySlots(World& world, EntityId holder, std::span<const EntitySlot> slots)
{
    const EntitySlots made{ .List = EntitySlotStoreOf(world).Lists().Make(slots) };
    if (world.HasComponent<EntitySlots>(holder))
        world.ReplaceComponent<EntitySlots>(holder, made);
    else
        world.AddComponent<EntitySlots>(holder, made);
}

const EntitySlot* FindEntitySlot(std::span<const EntitySlot> slots, std::string_view key)
{
    const auto found = std::ranges::find(slots, key, &EntitySlot::Key);
    return found != slots.end() ? &*found : nullptr;
}

bool SlotHolds(const EntitySlot& slot, EntityId entity, PersistentEntityId identity)
{
    return std::ranges::any_of(slot.Entities, [&](const PersistableRef& ref) {
        return (entity.IsValid() && ref.Entity == entity) || (identity.IsValid() && ref.Target == identity);
    });
}

AuthoredReading ReadSlotEntity(const World& world, std::span<const EntitySlot> slots, std::string_view key,
                               AuthoredValue& scratch)
{
    const EntitySlot* slot = FindEntitySlot(slots, key);
    if (slot == nullptr || slot->Entities.empty())
        return AuthoredReading::Without(AuthoredAbsence::Gone);
    if (slot->Entities.size() > 1)
        return AuthoredReading::Nothing();
    const FoundEntity found = FindEntity(world, slot->Entities.front());
    if (found.Presence != EntityPresence::Here)
        return AuthoredReading::Without(found.Presence == EntityPresence::Away ? AuthoredAbsence::Away
                                                                               : AuthoredAbsence::Gone);
    scratch = AuthoredValue::Entity(found.Entity);
    return { .Value = &scratch };
}
