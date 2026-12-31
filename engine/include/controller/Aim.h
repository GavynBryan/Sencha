#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>

class World;
struct LookOrientation;
enum class RelocationOutcome : std::uint8_t;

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

// `direction` turned that many degrees to its right and then up, levelled by `entity`'s up. Unturned when it has no
// level right.
[[nodiscard]] Vec3d TurnedRightAndUp(const World& world, EntityId entity, const Vec3d& direction, float rightDegrees,
                                     float upDegrees);

// `entity`'s LookOrientation, or for a body with none, level along the way it faces. In its gravity frame.
[[nodiscard]] LookOrientation LookOf(const World& world, EntityId entity);

// Turns `entity`'s aim and body to face `yaw` about its own up, its pitch kept, by relocating it in place: a turn the
// authority makes reaches the owner of the entity (docs/gameplay/relocation.md, "A turn in place").
RelocationOutcome FaceYaw(World& world, EntityId entity, float yaw);
