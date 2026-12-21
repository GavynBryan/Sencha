#pragma once

#include <ecs/ComponentAnnotations.h>
#include <zone/CrossingRefusal.h>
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
    CrossingRefusal Refusal = CrossingRefusal::None;

    // Went through a link and has not stood since, so the rim of an opening in a floor
    // catches it when it steers there (docs/zone/links.md, "Openings in a floor").
    SENCHA_FIELD("fell_through")
    SENCHA_OWNER_ONLY
    bool FellThrough = false;

    friend bool operator==(const LinkCrossing&, const LinkCrossing&) = default;
};

static_assert(std::is_trivially_copyable_v<LinkCrossing>);

// The aperture a crossing under way is at: the one entered until it commits, the exit after.
[[nodiscard]] constexpr DockSide CrossingApertureSide(const LinkCrossing& crossing)
{
    if (crossing.Phase != CrossingPhase::Committed)
        return crossing.Entered;
    return crossing.Entered == DockSide::A ? DockSide::B : DockSide::A;
}

[[nodiscard]] constexpr bool CrossingIsAt(const LinkCrossing& crossing, LinkId link, DockSide side)
{
    return crossing.Phase != CrossingPhase::Clear && crossing.Link == link && CrossingApertureSide(crossing) == side;
}

#if !defined(SENCHA_CODEGEN)
#  include <movement/components/LinkCrossing.sencha.h>
#endif
