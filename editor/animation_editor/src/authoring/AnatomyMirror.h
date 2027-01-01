#pragma once

#include <anatomy/AnatomyData.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <optional>
#include <span>

struct SkeletonData;

// A character's two sides are across the model's x = 0, and are matched by where bones stand in the bind pose.
// Everywhere here `bound` is BoundJoints of the skeleton.

// The joint standing where this one would across the middle. None where nothing does, or for one in the middle.
[[nodiscard]] std::optional<std::uint16_t> OppositeJoint(const SkeletonData& skeleton,
                                                         std::span<const Transform3f> bound, std::uint16_t joint);
[[nodiscard]] bool IsOnTheLeft(const Vec3d& position);

// A direction in the bone `from`, as its mirror image across the middle lies in the bone `to`.
[[nodiscard]] Vec3d MirroredDirection(const Vec3d& direction, const Transform3f& from, const Transform3f& to);
// The same shape, or the same joint, seen across the middle: from the space of the bone `from` to the bone `to`.
[[nodiscard]] CollisionShape MirroredShape(const CollisionShape& shape, const Transform3f& from, const Transform3f& to);
[[nodiscard]] AnatomyJoint MirroredJoint(const AnatomyJoint& joint, const Transform3f& from, const Transform3f& to);
