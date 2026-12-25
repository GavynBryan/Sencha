#pragma once

#include <ecs/CachedQuery.h>
#include <gameplay_tags/GameplayTagId.h>
#include <physics/components/HitRegion.h>
#include <world/transform/TransformComponents.h>

#include <optional>

struct HitRegionHit
{
    EntityId Part;
    GameplayTagId Region;
    float Distance = 0.0f;
};

// A ray or a sweep that has struck something.
struct HitStrike
{
    EntityId Target;
    GameplayTagId Region{}; // the one the hit itself names, as a body of parts does
    Vec3d From = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward(); // unit
    float Distance = 0.0f;
};

// Which part of an entity a strike landed on. Owner thread.
class HitRegionResolver
{
public:
    // The region the hit names, or the HitRegion of the target that it goes into. None where there is neither.
    [[nodiscard]] GameplayTagId RegionStruck(const World& world, const HitStrike& strike);

    // The region on `target`, or on an entity whose parent it is, that the ray
    // enters first; ties go to the higher priority, then the lower entity.
    // Nullopt when the ray crosses none within `maxDistance`.
    [[nodiscard]] std::optional<HitRegionHit> Resolve(const World& world, EntityId target, const Vec3d& origin,
                                                      const Vec3d& unitDirection, float maxDistance);

private:
    CachedQuery<Query<Read<HitRegion>, Read<WorldTransform>>> Regions;
};
