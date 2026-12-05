#pragma once

#include <cstdint>

// Why a link end would not take an entity (docs/zone/links.md, "Who may cross").
enum class LinkCrossingRefusal : std::uint8_t
{
    None,
    // The link's other zone is not resident.
    DestinationNotResident,
    NotUpright,
    // The link does not carry travellers in from this aperture.
    Direction,
    DestinationNoPhysics,
    // A zone-owned character's logic would stop in the zone it enters.
    DestinationNoLogic,
    // An authored zone-owned entity would leave its own zone's partition; nothing records that yet.
    AuthoredZoneOwned,
    // Back through the exit before the capsule cleared it.
    ReverseBeforeClear,
    // The relocation itself refused a member of the character's group.
    RelocationRefused,
    Count,
};

