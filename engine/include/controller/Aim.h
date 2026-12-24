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

// Where `entity` aims from and toward, in the world: its position plus its AimOrigin
// turned with its yaw, along its LookOrientation, both measured in its gravity frame. A
// body with no LookOrientation aims along its rotation.
[[nodiscard]] Aim AimOf(const World& world, EntityId entity);

// The point `offset` metres right, up and forward of `entity`'s aim origin, its right
// levelled by its up. The aim origin itself for no offset, or when it has no level right.
[[nodiscard]] Vec3d AimPointOf(const World& world, EntityId entity, const Vec3d& offset);

// `entity`'s LookOrientation, or for a body with none, level along the way it faces. In its gravity frame.
[[nodiscard]] LookOrientation LookOf(const World& world, EntityId entity);

// Turns `entity`'s aim and body to face `yaw` about its own up, its pitch kept.
void FaceYaw(World& world, EntityId entity, float yaw);
