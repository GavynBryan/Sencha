#pragma once

#include <navigation/NavQueryContext.h>
#include <navigation/NavigationTypes.h>
#include <zone/WorldPartitionManifest.h>

#include <cstdint>
#include <optional>
#include <span>

class ZoneNavigation;

// Navigation through docks: where a zone's walkable surface meets a dock, and
// where going through it lands; zone/DockRoute.h says which dock to leave by. A dock is the endpoint of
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

class RuntimeWorld;
class World;

// The landing of `dock` on the zone beyond's first navigation profile, for a zone
// hunt's arrival; nullopt when that zone has no navigation.
[[nodiscard]] std::optional<Vec3d> NavZoneLanding(const RuntimeWorld& runtime, const DockEndpoint& dock);

// Registers NavZoneLanding as the zone layer's landing (docs/zone/hunting.md).
void InstallNavigationZoneLanding(World& world);
