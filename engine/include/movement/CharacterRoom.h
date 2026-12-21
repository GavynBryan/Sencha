#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

#include <optional>
#include <span>

class PhysicsWorld;
struct ApertureFrame;
struct CharacterController;

// Where a character's capsule has room, at a pose and around an aperture.

// Whether the character's capsule, less ApertureTolerance::CapsuleRoom, meets no
// solid body but its own standing at `centre`, with `staticCollision` for the
// static geometry there. Other characters do not count, and the capsule stands
// along world up.
[[nodiscard]] bool CharacterHasRoomAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                                      const Vec3d& centre, StaticCollisionSource staticCollision);

// Sorts places to try by how far they are from `centre`.
void NearestFirst(std::span<Vec3d> candidates, const Vec3d& centre);

// How far the capsule's centre stands off a plane it touches, its axis along `up`.
[[nodiscard]] float CapsuleStandOff(const CharacterController& shape, const Vec3d& normal, const Vec3d& up);

// Where the capsule stands at `place`, its centre moved along `up` by as much as its feet or head would
// otherwise be in something. None without room, or where anything but `within` is between there and `from`.
[[nodiscard]] std::optional<Vec3d> RoomToStepOut(const PhysicsWorld& physics, EntityId entity, EntityId within,
                                                 const CharacterController& shape, const Vec3d& up, const Vec3d& from,
                                                 const Vec3d& place, StaticCollisionSource around);

// The nearest pose in front of the aperture's plane where the capsule has room against
// `around`: straight out from `centre`, or pulled inside the rectangle it fits. Null physics
// has room everywhere.
[[nodiscard]] std::optional<Vec3d> NearestRoomInFront(const PhysicsWorld* physics, EntityId entity,
                                                      const CharacterController& shape, const ApertureFrame& frame,
                                                      const Vec3d& up, const Vec3d& centre,
                                                      StaticCollisionSource around);

// Where a capsule standing along `up` has room once its centre came out of the aperture at
// `centre`: there, or beside it by at most half its height (docs/zone/links.md, "Crossing upright").
[[nodiscard]] std::optional<Vec3d> NearestRoomToStandUp(const PhysicsWorld& physics, EntityId entity,
                                                        const CharacterController& shape,
                                                        const ApertureFrame& frame, const Vec3d& up,
                                                        const Vec3d& centre, StaticCollisionSource around);

// The nearest pose standing beside an aperture in a floor that the capsule reaches from over
// the opening without meeting anything: clear of the opening, or with no room there, at its edge.
[[nodiscard]] std::optional<Vec3d> NearestRoomOnRim(const PhysicsWorld& physics, EntityId entity,
                                                    const CharacterController& shape, const ApertureFrame& frame,
                                                    const Vec3d& up, const Vec3d& centre,
                                                    StaticCollisionSource around);

// The pose at the edge of that aperture, on the side `centre` touches and `wishDir` steers for. None
// when it steers for no side it touches, or that side has no room.
[[nodiscard]] std::optional<Vec3d> RoomOnRimSteeredFor(const PhysicsWorld& physics, EntityId entity,
                                                       const CharacterController& shape, const ApertureFrame& frame,
                                                       const Vec3d& up, const Vec3d& centre, const Vec3d& wishDir,
                                                       StaticCollisionSource around);
