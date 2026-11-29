#pragma once

#include <navigation/NavQueryContext.h>
#include <navigation/NavigationTypes.h>
#include <zone/WorldPartitionManifest.h>

#include <cstdint>
#include <optional>
#include <span>

class WorldPartitionIndex;
class ZoneNavigation;

// Navigation through docks: where a zone's walkable surface meets a dock, where
// going through it lands, and which dock to leave by. A dock is the endpoint of
// the zone being left, its normal pointing into the zone beyond. See
// docs/navigation/runtime.md, "Through docks".

// The middle of the part of the polygon nearest the dock's middle that lies
// within reach of its rectangle, so a long edge across a narrow dock counts.
// `within`, sorted ascending, limits the polygons considered; empty considers
// every polygon the request may walk.
[[nodiscard]] std::optional<NavLocation> NavDockMouth(const ZoneNavigation& zone, NavQueryContext& context,
                                                      const NavQueryRequest& request, const DockEndpoint& dock,
                                                      std::span<const std::uint64_t> within = {});

// The dock's middle carried a step along its normal, dropped onto `beyond`'s
// floor below it, so a dock in a floor is a drop.
[[nodiscard]] std::optional<NavLocation> NavDockLanding(const ZoneNavigation& beyond, NavQueryContext& context,
                                                        const NavQueryRequest& request, const DockEndpoint& dock);

// The first dock on a way from `from` to `to` through the fewest docks, each
// gone through a way it allows, searching docks in ascending id. Null when no
// such way exists or `from` is `to`. Links have no positions and are not
// walked.
[[nodiscard]] const DockEndpoint* NavFirstDockToward(const WorldPartitionIndex& index, ZoneId from, ZoneId to);
