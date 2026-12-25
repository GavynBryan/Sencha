#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>

class World;
struct RayStart;

// Where a shot is stored: with its instigator, or past an opening in the zone it starts in, unless nothing would fly it
// there because that zone's logic does not run.
[[nodiscard]] StoragePartitionId PartitionOfShot(const World& world, EntityId instigator, const Vec3d& launchedFrom,
                                                 const RayStart& start);
// For a shot stored with its instigator all the same: that it stands in the zone it starts in, which draws it.
void RecordWhereShotStands(World& world, EntityId shot, const RayStart& start);
