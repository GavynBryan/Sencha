#pragma once

#include <core/assets/AssetLease.h>

#include <vector>

// A zone's resource: what its scene names, kept loaded until the zone goes. Entities hold what they show, but a name
// may be read after its entity has ended, as an effect another machine is told of is.
struct ZoneSceneAssets
{
    std::vector<AssetLease> Held;
};
