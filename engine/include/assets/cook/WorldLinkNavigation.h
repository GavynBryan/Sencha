#pragma once

#include <navigation/NavigationFile.h>
#include <zone/WorldPartitionManifest.h>

#include <vector>

// The navigation links a zone's same-zone world links give its navigation: one
// for each direction an upright link lets a traveller go, from in front of the
// aperture it enters to in front of the one it leaves (NavWorldLinkAnchor), of
// kind kNavWorldLinkTraversal. Read from the zone's cooked link endpoints, whose
// frames the world's topology cook wrote. A link that leaves the zone gives
// none: cross-zone routes wait for the cross-zone planner. In id order.
[[nodiscard]] std::vector<NavLinkRecord> WorldLinkNavLinks(const ZoneHeader& zone);
