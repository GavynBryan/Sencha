#pragma once

#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <inventory/ItemDefinition.h>
#include <math/geometry/3d/Transform3d.h>
#include <time/FrameClock.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>

class World;

inline constexpr std::uint32_t kItemContainerMostEntries = 0xFFFF;

enum class InventoryRefusal : std::uint8_t
{
    None,
    NotAuthority,
    Missing,
    NotAccepted,
    ContainerFull,
    TooDeep,
    NotPermitted,
    Withheld,
    NoZone,
};

template <>
struct EnumSchema<InventoryRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ InventoryRefusal::None, "none" },
        EnumValue{ InventoryRefusal::NotAuthority, "not_authority" },
        EnumValue{ InventoryRefusal::Missing, "missing" },
        EnumValue{ InventoryRefusal::NotAccepted, "not_accepted" },
        EnumValue{ InventoryRefusal::ContainerFull, "container_full" },
        EnumValue{ InventoryRefusal::TooDeep, "too_deep" },
        EnumValue{ InventoryRefusal::NotPermitted, "not_permitted" },
        EnumValue{ InventoryRefusal::Withheld, "withheld" },
        EnumValue{ InventoryRefusal::NoZone, "no_zone" },
    };
};

enum class ItemChangeClass : std::uint8_t
{
    Requested,
    Forced,
};

struct ItemMoveAdmission
{
    bool (*Admit)(const World& world, EntityId entry) = nullptr;
    void (*Moved)(World& world, EntityId entry, EntityId formerHolder) = nullptr;
};

// False, leaving the World's admission as it is, when another layer installed a different one.
[[nodiscard]] bool InstallItemMoveAdmission(World& world, const ItemMoveAdmission& admission);

struct InventoryResult
{
    InventoryRefusal Refusal = InventoryRefusal::None;
    EntityId Entry;
};

[[nodiscard]] const ItemDefinition* FindItemDefinition(const World& world, ItemId item);
[[nodiscard]] std::vector<EntityId> ItemsIn(const World& world, EntityId container);
[[nodiscard]] std::vector<EntityId> HeldEntries(const World& world, EntityId holder);
[[nodiscard]] EntityId ItemHolder(const World& world, EntityId item);
[[nodiscard]] bool MayUseItem(const World& world, EntityId actor, EntityId item);
[[nodiscard]] bool ItemIsWithin(const World& world, EntityId inner, EntityId outer);
[[nodiscard]] std::uint32_t ItemStackClamp(const ItemDefinition& item, std::uint32_t count);
[[nodiscard]] bool ItemStackHolds(const ItemDefinition& item, std::uint32_t count);
void SetItemCount(World& world, EntityId entry, std::uint32_t count, EntityId spender = {});
[[nodiscard]] bool ItemCarries(const World& world, const ItemDefinition& item, GameplayTagId tag);

struct ItemFilter
{
    ItemId Definition{};
    GameplayTagId Tag{};
    bool Within = false;
};

using ItemEntryVisitor = bool (*)(void* visitor, EntityId entry, std::uint32_t count, const ItemDefinition* item);

// Unspent matching entries in container order, a nested entry's contents after it; `item` is null for an
// item content never declared. The visitor returns false to stop.
void VisitItemEntries(const World& world, EntityId container, const ItemFilter& filter, void* visitor,
                      ItemEntryVisitor visit);

template <typename Visitor>
void ForEachItemEntry(const World& world, EntityId container, const ItemFilter& filter, Visitor&& visit)
{
    VisitItemEntries(world, container, filter, const_cast<void*>(static_cast<const void*>(std::addressof(visit))),
                     [](void* visitor, EntityId entry, std::uint32_t count, const ItemDefinition* item) {
                         return (*static_cast<std::remove_reference_t<Visitor>*>(visitor))(entry, count, item);
                     });
}

enum class ItemEntryPick : std::uint8_t
{
    First,
    Last,
};

[[nodiscard]] EntityId FindItemEntry(const World& world, EntityId container, const ItemFilter& filter,
                                     ItemEntryPick pick = ItemEntryPick::First);
[[nodiscard]] std::uint64_t CountItemUnits(const World& world, EntityId container, const ItemFilter& filter);

// The mode a record holding `mode` (a mode's WireKey) works in: that one, else the item's default; none without modes.
[[nodiscard]] const ItemMode* ItemModeOf(const ItemDefinition& item, std::uint32_t mode);
[[nodiscard]] const ItemMode* ItemModeNamed(const ItemDefinition& item, std::string_view key);
// What wearing it in `mode` maintains: its equip effects, then the mode's.
[[nodiscard]] std::vector<ItemEquipEffect> WornEffects(const ItemDefinition& item, const ItemMode* mode);
// Its equip effects and every mode's: all it may ever maintain.
[[nodiscard]] std::vector<ItemEquipEffect> EveryWornEffect(const ItemDefinition& item);

[[nodiscard]] const AuthoredValue* ItemPropertyOf(const ItemDefinition& item, GameplayTagId name);
[[nodiscard]] std::optional<double> ItemNumberOf(const ItemDefinition& item, GameplayTagId name);
// Each matching entry's count times the number its item states; an item stating none, or not a number, adds nothing.
[[nodiscard]] double ItemPropertyTotal(const World& world, EntityId container, GameplayTagId name,
                                       const ItemFilter& filter = {});

// Owner thread, outside any query, in the tick `now`.
class Inventory
{
public:
    Inventory(World& world, const FixedSimTime& now)
        : Entities(&world)
        , Now(now)
    {
    }

    InventoryResult Give(EntityId container, ItemId definition, std::uint32_t count);
    InventoryResult Take(EntityId pickup, EntityId into);
    InventoryResult Transfer(EntityId entry, EntityId into, std::uint32_t count,
                             ItemChangeClass change = ItemChangeClass::Requested);
    InventoryResult Drop(EntityId entry, const Transform3f& at, StoragePartitionId partition,
                         ItemChangeClass change = ItemChangeClass::Requested);
    InventoryResult Use(EntityId user, EntityId entry);
    // Takes `count` units of an entry out of the World, every unit when zero; an
    // entry left with none goes at the next inventory pass.
    InventoryResult Remove(EntityId entry, std::uint32_t count, ItemChangeClass change = ItemChangeClass::Requested);

private:
    World* Entities;
    FixedSimTime Now;
};
