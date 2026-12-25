#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>

class World;
struct ProjectileLaunch;
struct RayStart;

// The partition to store a shot in: its instigator's, or for one that starts past an opening that of the zone there. A
// zone outside the Logic set would not fly it, so its instigator's then too.
[[nodiscard]] StoragePartitionId PartitionToStoreShotIn(const World& world, const ProjectileLaunch& launch,
                                                        const RayStart& start);
// Says of a shot that starts past an opening which zone it starts in, where that is not the one it is stored in: views
// of that zone draw it. Changes nothing for any other shot.
void RecordZoneShotStartsIn(World& world, EntityId shot, const RayStart& start);
