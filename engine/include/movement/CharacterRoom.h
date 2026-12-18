#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

#include <optional>

class PhysicsWorld;
struct ApertureFrame;
struct CharacterController;

// Where a character's capsule has room, at a pose and around an aperture.

// Whether the character's capsule, less ApertureTolerance::CapsuleRoom, meets no
// solid body but its own standing at `centre`, with `staticCollision` for the
// static geometry there. Other characters do not count, and the capsule stands
// along world up (a character's own up is later work).
[[nodiscard]] bool CharacterHasRoomAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                                      const Vec3d& centre, StaticCollisionSource staticCollision);

// The nearest pose in front of the aperture's plane where the capsule has room against
// `around`: straight out from `centre`, or pulled inside the rectangle it fits. Null physics
// has room everywhere.
[[nodiscard]] std::optional<Vec3d> NearestRoomInFront(const PhysicsWorld* physics, EntityId entity,
                                                      const CharacterController& shape, const ApertureFrame& frame,
                                                      const Vec3d& up, const Vec3d& centre,
                                                      StaticCollisionSource around);

// The nearest pose standing beside an aperture in a floor that the capsule reaches from over
// the opening without meeting anything: clear of the opening, or with no room there, at its edge.
[[nodiscard]] std::optional<Vec3d> NearestRoomOnRim(const PhysicsWorld& physics, EntityId entity,
                                                    const CharacterController& shape, const ApertureFrame& frame,
                                                    const Vec3d& up, const Vec3d& centre,
                                                    StaticCollisionSource around);
