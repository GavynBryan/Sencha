#pragma once

#include <zone/WorldPartitionIds.h>

class World;

// An id for a link made during play, from the world's one mint of runtime identities, so a
// saved game carries it and no id is given twice. Invalid off the simulation authority.
[[nodiscard]] LinkId MintRuntimeLinkId(World& world);
