#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <zone/LinkCrossingRefusal.h>
#include <zone/ResolvedLinks.h>

#include <cstdint>
#include <optional>

class World;

// How a kind of traveller passes a link (docs/zone/links.md, "Who may cross").
enum class LinkTraveller : std::uint8_t
{
    // Its facing is held about world up, and a zone-owned one is stored in the zone it stands in.
    Character,
    // Any valid link carries it, and it stays stored where it was launched, as it does across a dock.
    Flight,
};

struct LinkAdmission
{
    LinkCrossingRefusal Refusal = LinkCrossingRefusal::None;
    // The exit zone's partition, when the entity is to move into it.
    std::optional<StoragePartitionId> Partition;
};

// Whether `entity` may cross the link end it entered, and where it is stored after.
[[nodiscard]] LinkAdmission AdmitLinkCrossing(const World& world, EntityId entity, const ResolvedLinkEnd& entered,
                                              LinkTraveller traveller);
