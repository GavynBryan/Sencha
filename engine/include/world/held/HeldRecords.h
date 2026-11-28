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

// How long what a holder of `scope`'s zone holds is kept beside the zone: docs/gameplay/held-records.md,
// "Records of authored holders". Detach and a save both ask it.
enum class HeldRecordKeeping : std::uint8_t
{
    None,
    // Kept while the zone is away, never saved.
    Session,
    Durable,
};

[[nodiscard]] HeldRecordKeeping KeepingOfHeld(const World& world, const ZoneStateStore& store, ZoneStateScope scope,
                                              EntityId holder);

void ParkHeldRecords(World& world, ZoneStateScope scope, std::span<const EntityId> holders);
// Destroys the records waiting for `holder`, which will not arrive; answers how many.
std::size_t DropRecordsAwaiting(World& world, PersistentEntityId holder);

void DestroyHeldRecords(World& world);
