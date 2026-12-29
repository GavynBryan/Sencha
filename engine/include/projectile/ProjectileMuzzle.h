#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <math/Vec.h>
#include <projectile/ProjectileState.h>

#include <cstdint>
#include <optional>
#include <vector>

class StoragePartitionSet;
class SystemOrder;
class World;
struct PresentationUpdateContext;

// This machine's own: how far off its path a projectile is drawn, from the socket it is seen to leave.
struct SENCHA_COMPONENT("sencha.projectile_muzzle") ProjectileMuzzle
{
    // Where the socket was from the projectile when it was first drawn, in the projectile's frame.
    Vec3d Offset = Vec3d::Zero();
    Vec3d LastDrawnAt = Vec3d::Zero();
    // The relocation LastDrawnAt is after; it means nothing beside a pose drawn after another.
    std::uint32_t LastDrawnSerial = 0;
    float MetresDrawn = 0.0f;
};

#if !defined(SENCHA_CODEGEN)
#  include <projectile/ProjectileMuzzle.sencha.h>
#endif

// The part of the muzzle's offset left after `metresDrawn` of a path joined at `joinsWithin`.
[[nodiscard]] float MuzzleOffsetLeft(float metresDrawn, float joinsWithin);

// Draws each projectile whose prefab names a muzzle socket from its instigator's, easing onto its
// path. Only children that inherit the presentation offset move: docs/gameplay/projectiles.md,
// "Leaving the muzzle".
class ProjectileMuzzleSystem
{
public:
    static void Order(SystemOrder& order);
    void PresentationUpdate(PresentationUpdateContext& ctx);
    void Place(World& world, const StoragePartitionSet& visible, double alpha);

private:
    void PlaceOne(World& world, EntityId projectile, double alpha);

    std::optional<Query<Read<ProjectileFlight>>> Flights;
    std::vector<EntityId> Drawn;
};
