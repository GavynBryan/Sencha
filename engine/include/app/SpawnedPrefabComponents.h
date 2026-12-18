#pragma once

#include <line/ContactLine.h>
#include <projectile/Projectile.h>
#include <world/ComponentSet.h>

// Authored on the root of a prefab the run spawns whole through
// NetPrefabSpawner, which refuses one that is not a single root entity.
using SpawnedPrefabComponents = ComponentSet<Projectile, ContactLine>;
