#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <zone/ZoneStateScope.h>
#include <zone/ZoneStateStore.h>

#include <cstddef>
#include <span>
#include <vector>

class World;

// Whether the game keeps level state (SavedGames::KeepLevelState): docs/gameplay/saves.md, "Level entities".
[[nodiscard]] bool KeepsLevelState(const World& world);

// Alive entities carrying a persistent id, in `partition`.
[[nodiscard]] std::vector<EntityId> IdentifiedEntitiesIn(World& world, StoragePartitionId partition);

// Records how `identified`, all of `scope`'s zone, deviate from what it authored:
// docs/plans/runtime-stable-identity.md, "Zone state memory". Only the authority captures.
void CaptureZoneState(World& world, ZoneStateScope scope, std::span<const EntityId> identified, ZoneCapture capture);

// Lets the sensor of each awaited occupant that is not there report that it left. Does nothing while what
// a zone gained is still being spawned: docs/physics/sensor-overlaps.md, "Across a load".
void SeedOccupantsThatLeft(World& world);

// On the authority, the account of `scope`'s zone, resident in `partition`, that a machine importing it
// as authored is sent: docs/zone/membership.md, "Client sync".
[[nodiscard]] ZoneAccount AccountZone(World& world, ZoneStateScope scope, StoragePartitionId partition);

// The ids that account names, without writing a member. An invalid scope authored nothing, which is the
// persistent partition of a level that imported nothing there.
[[nodiscard]] ZoneAccountIds AccountIdsOf(World& world, ZoneStateScope scope, StoragePartitionId partition);

// The `moved` gained payloads of `members`, authored entities `scope` did not author and its partition holds;
// one whose move no record names is written without an origin.
[[nodiscard]] std::vector<std::vector<std::byte>> MovedMemberPayloads(const World& world, ZoneStateScope scope,
                                                                      std::span<const PersistentEntityId> members);
