#pragma once

#include <authored/AuthoredEvaluator.h>
#include <core/containers/ListPool.h>
#include <core/identity/Id.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <world/identity/PersistableRef.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

class World;

// The other entities an entity's logic works with, each under a name its responses
// and its graph read it by. docs/gameplay/entity-slots.md.

inline constexpr std::size_t kEntitySlotCapacity = 16;
// The most entities one slot holds.
inline constexpr std::size_t kEntitySlotMost = 16;

struct EntitySlot
{
    std::string Key;
    std::vector<PersistableRef> Entities;

    bool operator==(const EntitySlot&) const = default;
};

using EntitySlotLists = ListPool<struct EntitySlotListTag, EntitySlot>;

struct SENCHA_COMPONENT("sencha.entity_slots") SENCHA_SAVED EntitySlots
{
    EntitySlotLists::HandleType List{};
};

static_assert(std::is_trivially_copyable_v<EntitySlots>);

template <>
struct ComponentTraits<EntitySlots>
{
    static void OnAdd(EntitySlots& slots, World& world, EntityId holder);
    static void OnRemove(const EntitySlots& slots, World& world, EntityId holder);
};

// Every entity's slots in one World, and which entities each is in a slot of.
class EntitySlotStore
{
public:
    [[nodiscard]] const EntitySlotLists& Lists() const { return Pool; }
    [[nodiscard]] EntitySlotLists& Lists() { return Pool; }

    void Add(EntityId holder, EntitySlots slots);
    void Remove(EntityId holder, EntitySlots slots);

    // Appends whoever has `entity`, or what carries `identity`, in a slot: in no order, and some more than once.
    void CollectHolders(EntityId entity, PersistentEntityId identity, std::vector<EntityId>& out) const;

private:
    EntitySlotLists Pool;
    std::unordered_map<EntityId, std::vector<EntityId>, EntityIdHash> ByEntity;
    std::unordered_map<PersistentEntityId, std::vector<EntityId>> ByIdentity;
};

// The World's, created on first use.
[[nodiscard]] EntitySlotStore& EntitySlotStoreOf(World& world);

[[nodiscard]] std::span<const EntitySlot> EntitySlotsOf(const World& world, EntityId holder);
void SetEntitySlots(World& world, EntityId holder, std::span<const EntitySlot> slots);

// Null when there is no slot of that name.
[[nodiscard]] const EntitySlot* FindEntitySlot(std::span<const EntitySlot> slots, std::string_view key);
[[nodiscard]] bool SlotHolds(const EntitySlot& slot, EntityId entity, PersistentEntityId identity);

// The one entity in the slot named `key`, or why there is none to read. A slot that holds several has no one value.
[[nodiscard]] AuthoredReading ReadSlotEntity(const World& world, std::span<const EntitySlot> slots,
                                             std::string_view key, AuthoredValue& scratch);

#if !defined(SENCHA_CODEGEN)
#  include <logic/EntitySlots.sencha.h>
#endif
