#pragma once

#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <equipment/EquipmentLayout.h>
#include <inventory/Inventory.h>
#include <time/FrameClock.h>

#include <cstdint>
#include <span>
#include <string_view>

class World;
struct EquipmentRecord;

enum class EquipmentRefusal : std::uint8_t
{
    None,
    NotAuthority,
    Missing,
    NotPermitted,
    NotEquippable,
    AlreadyEquipped,
    NoSlot,
    NotAccepted,
    Locked,
    GrantRoom,
    TagRoom,
    MissingAttribute,
    NotMaintained,
    Undeclared,
    Unmet,
};

template <>
struct EnumSchema<EquipmentRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ EquipmentRefusal::None, "none" },
        EnumValue{ EquipmentRefusal::NotAuthority, "not_authority" },
        EnumValue{ EquipmentRefusal::Missing, "missing" },
        EnumValue{ EquipmentRefusal::NotPermitted, "not_permitted" },
        EnumValue{ EquipmentRefusal::NotEquippable, "not_equippable" },
        EnumValue{ EquipmentRefusal::AlreadyEquipped, "already_equipped" },
        EnumValue{ EquipmentRefusal::NoSlot, "no_slot" },
        EnumValue{ EquipmentRefusal::NotAccepted, "not_accepted" },
        EnumValue{ EquipmentRefusal::Locked, "locked" },
        EnumValue{ EquipmentRefusal::GrantRoom, "grant_room" },
        EnumValue{ EquipmentRefusal::TagRoom, "tag_room" },
        EnumValue{ EquipmentRefusal::MissingAttribute, "missing_attribute" },
        EnumValue{ EquipmentRefusal::NotMaintained, "not_maintained" },
        EnumValue{ EquipmentRefusal::Undeclared, "undeclared" },
        EnumValue{ EquipmentRefusal::Unmet, "unmet" },
    };
};

struct EquipmentResult
{
    EquipmentRefusal Refusal = EquipmentRefusal::None;
    std::uint32_t Record = 0;
};

// Owner thread, outside any query, in the tick `now`.
class Equipment
{
public:
    Equipment(World& world, const FixedSimTime& now)
        : Entities(&world)
        , Now(now)
    {
    }

    EquipmentResult Equip(EntityId wearer, EntityId entry, std::string_view slot = {});
    EquipmentResult Unequip(EntityId wearer, std::string_view slot, ItemChangeClass change = ItemChangeClass::Requested);
    EquipmentResult UnequipRecord(EntityId wearer, std::uint32_t record,
                                  ItemChangeClass change = ItemChangeClass::Requested);
    EquipmentResult Cycle(EntityId wearer, std::string_view group);
    // Selects a mode of a worn record's item, ending the last mode's effect and maintaining this one's.
    EquipmentResult SelectMode(EntityId wearer, std::uint32_t record, std::string_view mode);
    // Selects the next mode in `group`, every mode when it is empty, in the item's order and passing over any
    // it cannot select. A record in a mode outside the group takes the group's first it can.
    EquipmentResult NextMode(EntityId wearer, std::uint32_t record, std::string_view group);

private:
    World* Entities;
    FixedSimTime Now;
};

[[nodiscard]] EquipmentRefusal ResolveEquipmentSlots(const World& world, const EquipmentLayout& layout,
                                                     std::span<const EquipmentRecord> worn, const ItemDefinition& item,
                                                     std::string_view asked, std::uint32_t& mask, std::uint8_t& primary);

[[nodiscard]] bool ItemTakesSlotFirst(const World& world, const EquipmentLayout& layout, std::uint8_t slot,
                                      const ItemDefinition& item);

[[nodiscard]] bool EquipRequirementMet(const World& world, EntityId wearer, const ItemDefinition& item);
// Whether the wearer meets a mode's requirement, so it may be selected.
[[nodiscard]] bool ItemModeAllowed(const World& world, EntityId wearer, const ItemMode& mode);
[[nodiscard]] bool EquipmentWearerLocked(const World& world, EntityId wearer);
[[nodiscard]] bool EquipmentRecordLocked(const World& world, EntityId wearer, const EquipmentRecord& record);

void EndEquipmentRecord(World& world, EntityId wearer, std::size_t index);
void EndMaintained(World& world, const EquipmentRecord& record);

[[nodiscard]] LeaseOwner EquipmentRecordOwner(EntityId source, std::uint32_t record);

std::size_t ReconcileEquipment(World& world, EntityId wearer, const FixedSimTime& now);
void DeriveDueEquipmentRecords(World& world, EntityId wearer, const FixedSimTime& now);
// Puts every record in a mode its wearer no longer meets the requirement of, or its item no longer has, back in
// the item's default mode, to be derived again.
void FallBackToAllowedModes(World& world, EntityId wearer);

EquipmentLayoutId RedefineEquipmentLayout(World& world, std::string_view name, EquipmentLayout layout);
