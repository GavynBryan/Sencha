#pragma once

#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneId.h>

class WorldPartitionIndex;

// The first dock on a way from `from` to `to` through the fewest docks, each
// gone through a way it allows, searching docks in ascending id. Null when no
// such way exists or `from` is `to`. Links have no positions and are not
// walked.
[[nodiscard]] const DockEndpoint* FirstDockToward(const WorldPartitionIndex& index, ZoneId from, ZoneId to);
