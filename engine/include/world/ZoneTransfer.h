#pragma once

#include <ecs/EntityId.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <optional>

class World;

// One root's move into a zone. Membership is the storage partition; this is the
// one way a live entity changes zone (docs/zone/membership.md).
struct ZoneTransfer
{
    EntityId Entity;
    // Invalid names the persistent partition.
    ZoneId Destination;
};

enum class ZoneTransferOutcome : std::uint8_t
{
    Moved,
    AlreadyThere,
    Gone,
    // A child's zone is its parent's.
    Parented,
    // A held record's zone is its holder's.
    Held,
    DestinationNotResident,
};

// Why MoveEntitiesToZones would not move `entity` wherever it sent it, asked
// before anything else acts on it; nullopt when it would.
[[nodiscard]] std::optional<ZoneTransferOutcome> ZoneTransferRefusal(const World& world, EntityId entity);
