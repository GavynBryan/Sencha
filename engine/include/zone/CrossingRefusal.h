#pragma once

#include <cstdint>

// Why a dock or link end would not take an entity (docs/zone/membership.md, "Who may cross").
enum class CrossingRefusal : std::uint8_t
{
    None,
    // The zone past the end is not resident.
    DestinationNotResident,
    NotUpright,
    // The edge does not carry travellers in from this side.
    Direction,
    DestinationNoPhysics,
    // A zone-owned character's logic would stop in the zone it enters.
    DestinationNoLogic,
    // A zone-owned entity without CrossesZones would leave the zone that stores it.
    BoundToZone,
    // MoveEntitiesToZones would not move it: a child, or held by another zone's record.
    TransferRefused,
    // Back behind a link's exit outside the rectangle it fits before the capsule cleared it.
    ReverseBeforeClear,
    // The relocation, or the transfer after it, refused a member of the character's group.
    RelocationRefused,
    // The capsule would not have room where it comes out.
    ExitBlocked,
    // The link's local collision sets are not built, so its apertures are solid.
    NoLocalCollision,
    Count,
};

[[nodiscard]] const char* CrossingRefusalName(CrossingRefusal refusal);
