#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <navigation/NavQueryContext.h>
#include <navigation/NavigationTypes.h>
#include <zone/WorldPartitionManifest.h>

#include <cstdint>
#include <optional>
#include <span>

class ZoneNavigation;

// Navigation through openings between zones: where a zone's walkable surface
// meets a dock's rectangle or a link's aperture, and where going through it
// lands; zone/DockRoute.h says which dock to leave by. A dock is the endpoint
// of the zone being left (DockEndpoint::Frame), its normal pointing into the
// zone beyond. See docs/navigation/runtime.md, "Through docks".

// Which side of its plane an opening is walked into from: a dock's either, a
// link aperture's front only.
enum class NavApertureSides : std::uint8_t
{
    Both,
    Front,
};

// The middle of the part of the polygon nearest the opening's middle that lies
// within reach of its rectangle on `sides`, so a long edge across a narrow
// opening counts. `within`, sorted ascending, limits the polygons considered;
// empty considers every polygon the request may walk.
[[nodiscard]] std::optional<NavLocation> NavApertureMouth(const ZoneNavigation& zone, NavQueryContext& context,
                                                          const NavQueryRequest& request, const ApertureFrame& frame,
                                                          NavApertureSides sides,
                                                          std::span<const std::uint64_t> within = {});

// The opening's middle carried a step along its normal, which points into
// `beyond`, dropped onto `beyond`'s floor below it, so a dock in a floor is a
// drop.
[[nodiscard]] std::optional<NavLocation> NavApertureLanding(const ZoneNavigation& beyond, NavQueryContext& context,
                                                            const NavQueryRequest& request, const ApertureFrame& frame);

struct NavDockArrivalPoint
{
    Vec3d Position = Vec3d::Zero();
    // On the floor beyond; otherwise a step past the dock's middle.
    bool OnFloor = false;
};

// Where going through `dock` puts a traveller on `request`'s profile and
// policy: its landing on `beyond`'s floor (NavApertureLanding on the dock's
// frame), else a step past the plane when `beyond` is null, lacks the profile,
// or has no floor there. Navigation's dock legs and zone hunts both arrive here.
[[nodiscard]] NavDockArrivalPoint NavDockArrival(const ZoneNavigation* beyond, NavQueryContext& context,
                                                 NavQueryRequest request, const DockEndpoint& dock);
