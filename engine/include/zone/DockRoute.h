#pragma once

#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneId.h>

class WorldPartitionIndex;

// The first dock on a way from `from` to `to` through the fewest docks, the one
// search navigation, zone hunts and their landings share. It expands as zone
// demand does: each dock gone through a way it allows (EndpointAllowsOutgoing),
// and never past a second graph (ZoneGraphMayExpand). Docks are searched in
// ascending id. Links are not walked, since nothing yet places a traveller
// through one, and gates are not read (docs/deferred.md, "Routing around a
// closed gate"). Null when no such way exists or `from` is `to`.
[[nodiscard]] const DockEndpoint* FirstDockToward(const WorldPartitionManifest& manifest,
                                                  const WorldPartitionIndex& index, ZoneId from, ZoneId to);
