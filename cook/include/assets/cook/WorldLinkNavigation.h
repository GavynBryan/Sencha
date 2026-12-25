#pragma once

#include <navigation/NavigationFile.h>
#include <zone/WorldPartitionManifest.h>

#include <vector>

// One navigation link for each way an upright link within the zone lets a
// traveller through, from the zone's cooked link endpoints; a link leaving the
// zone gives none (docs/navigation/runtime.md, "Through a world link").
[[nodiscard]] std::vector<NavLinkRecord> WorldLinkNavLinks(const ZoneHeader& zone);
