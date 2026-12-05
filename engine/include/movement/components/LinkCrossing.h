#pragma once

#include <ecs/ComponentAnnotations.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
#include <type_traits>

// docs/zone/links.md, "Character traversal".
enum class CrossingPhase : std::uint8_t
{
    Clear,
    // The capsule reaches the plane of the aperture it entered; its centre is still in front.
    Overlapping,
    // Relocated through the link; held until the capsule clears the exit plane.
    Committed,
};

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
    // Nothing records an authored entity leaving its zone yet.
    AuthoredZoneOwned,
    // Back through the exit before the capsule cleared it.
    ReverseBeforeClear,
    // The relocation itself refused a member of the character's group.
    RelocationRefused,
    Count,
};

// A character's passage through one link. Never saved; the link is looked up by
// id each tick, so it holds nothing that outlives a zone. Sent to the owner,
// whose replay resumes from it.
struct SENCHA_COMPONENT("sencha.link_crossing")
       SENCHA_SCHEMA("LinkCrossing")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
LinkCrossing
{
    SENCHA_FIELD("link")
    SENCHA_OWNER_ONLY
    LinkId Link{};

    // The aperture whose front the character entered.
    SENCHA_FIELD("entered")
    SENCHA_OWNER_ONLY
    DockSide Entered = DockSide::A;

    SENCHA_FIELD("phase")
    SENCHA_OWNER_ONLY
    CrossingPhase Phase = CrossingPhase::Clear;

    // Why the plane last held the character at this aperture. A machine that
    // is not the authority keeps the authority's answer (docs/zone/links.md, "On a client").
    SENCHA_FIELD("refusal")
    SENCHA_OWNER_ONLY
    LinkCrossingRefusal Refusal = LinkCrossingRefusal::None;
};

static_assert(std::is_trivially_copyable_v<LinkCrossing>);

#if !defined(SENCHA_CODEGEN)
#  include <movement/components/LinkCrossing.sencha.h>
#endif
