#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

class World;
struct LookOrientation;

struct Aim
{
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward();
};

// Where `entity` aims from and toward: its position plus its AimOrigin turned with
// its yaw, along its LookOrientation. A body with no LookOrientation aims along its
// rotation.
[[nodiscard]] Aim AimOf(const World& world, EntityId entity);

// `entity`'s LookOrientation, or for a body with none, level along its yaw.
[[nodiscard]] LookOrientation LookOf(const World& world, EntityId entity);

// Turns `entity`'s aim and body to face `yaw` about world up, its pitch kept.
void FaceYaw(World& world, EntityId entity, float yaw);
