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

// A character's passage through one link. Never saved; the link is looked up by
// id each tick, so it holds nothing that outlives a zone.
struct SENCHA_COMPONENT("sencha.link_crossing") LinkCrossing
{
    LinkId Link{};
    // The aperture whose front the character entered.
    DockSide Entered = DockSide::A;
    CrossingPhase Phase = CrossingPhase::Clear;
};

static_assert(std::is_trivially_copyable_v<LinkCrossing>);

#if !defined(SENCHA_CODEGEN)
#  include <movement/components/LinkCrossing.sencha.h>
#endif
