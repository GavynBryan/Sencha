#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <zone/ContentRiskRecord.h>
#include <zone/WorldTopologyCook.h>

#include <span>
#include <string_view>
#include <vector>

// The rule each link record carries, for whoever reads the records back.
namespace LinkRule
{
    inline constexpr std::string_view EndpointOne = "partition.link.endpoint_one";
    inline constexpr std::string_view EndpointSame = "partition.link.endpoint_same";
    inline constexpr std::string_view EndpointNotAperture = "partition.link.endpoint_not_aperture";
    inline constexpr std::string_view ZoneMismatch = "partition.link.zone_mismatch";
    inline constexpr std::string_view ApertureInvalid = "partition.link.aperture_invalid";
    inline constexpr std::string_view ApertureClaimedTwice = "partition.link.aperture_claimed_twice";
    inline constexpr std::string_view ExtentsDiffer = "partition.link.extents_differ";
    inline constexpr std::string_view ExitRiseInvalid = "partition.link.exit_rise_invalid";
    inline constexpr std::string_view ExitRiseTooLow = "partition.link.exit_rise_too_low";
    inline constexpr std::string_view ZonesOverlap = "partition.link.zones_overlap";
    inline constexpr std::string_view ApertureUnlinked = "partition.link.aperture_unlinked";
    // Judged over the documents that hold links, which only the editor and its cook read.
    inline constexpr std::string_view NoApertures = "partition.link.no_apertures";
    inline constexpr std::string_view ZoneUnknown = "partition.link.zone_unknown";
    inline constexpr std::string_view OutsideWorldScene = "partition.link.outside_world_scene";
}

// Whether a character `characterHeight` tall that comes out of `exit` slowly has its feet up at the rim
// at the top of its rise. Only an exit in a floor has a rim to clear.
[[nodiscard]] bool SlowArrivalClearsRim(const ApertureFrame& exit, float minimumExitRise, float characterHeight);

// Whether each authored link is well formed against the apertures collected
// from `collectedZones`: link records sorted by link id then rule, then the
// unlinked-aperture warnings by aperture id. A reference into a zone that was
// not collected is not judged. `characterHeight` is that of who walks the level.
// docs/zone/links.md, "Validation".
[[nodiscard]] std::vector<ContentRiskRecord> ValidateAuthoredLinks(
    const WorldPartitionManifest& manifest,
    std::span<const AuthoredDockCookInput> docks,
    std::span<const AuthoredLinkCookInput> links,
    std::span<const AuthoredApertureCookInput> apertures,
    std::span<const ZoneId> collectedZones,
    float characterHeight);
