#pragma once

#include <core/identity/Id.h>
#include <ecs/ArchetypeSignature.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <zone/ZoneStateScope.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

class HeldRecordIndex;
class World;
class ZoneStateStore;

HeldRecordIndex& InstallHeldRecords(World& world);

void HoldRecord(World& world, EntityId record, EntityId holder, std::optional<std::uint16_t> position = {});

void NameHeldHolder(World& world, EntityId record);

// The columns `values` names are left unwritten for World::InitializeComponent.
[[nodiscard]] EntityId PlaceHeldRecord(World& world, EntityId holder, ArchetypeSignature values,
                                       std::optional<std::uint16_t> position = {});

void NoteHeldRecordChanged(World& world, EntityId record);

// Owner thread, outside any query.
void SettleHeldRecords(World& world);

enum class HeldRecordKeeping : std::uint8_t
{
    None,
    Session,
    Durable,
};

[[nodiscard]] HeldRecordKeeping KeepingOfHeld(const World& world, const ZoneStateStore& store, ZoneStateScope scope,
                                              EntityId holder);

void ParkHeldRecords(World& world, ZoneStateScope scope, std::span<const EntityId> holders);

// The authored records `holder` holds, and what they hold, leave their authored identity and group, as when they
// follow it into another zone. Authority only.
void LeaveAuthoredHeldRecords(World& world, EntityId holder);
// Destroys the records waiting for `holder`, which will not arrive; answers how many.
std::size_t DropRecordsAwaiting(World& world, PersistentEntityId holder);

void DestroyHeldRecords(World& world);
