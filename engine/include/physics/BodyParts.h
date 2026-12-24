#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsTypes.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

// Several times what a skeleton needs. A query that reaches a body looks at the bounds of every part of it.
inline constexpr std::size_t kMostBodyParts = 64;

struct BodyPart
{
    CollisionShape Shape;
    Transform3f Place = Transform3f::Identity(); // in the body's space
    GameplayTagId Region{};                      // what a query that strikes it answers with
};

// For a character whose capsule has stopped meeting Shot: shots strike it, sight does not, and a query on any
// channel does.
inline constexpr CollisionFilter kShotTargetCollision{ .Is = CollisionChannels::Character,
                                                       .Meets = CollisionChannels::Shot };

struct BodyOfPartsDesc
{
    std::span<const BodyPart> Parts{};
    Vec3d Position = Vec3d::Zero();
    Quatf Rotation = Quatf::Identity();
    uint64_t UserData = 0; // PackEntity of whoever a hit is to name
    CollisionFilter Collision = kShotTargetCollision;
};

// Why PhysicsWorld would refuse to make a body of them.
enum class BodyPartsFault : uint8_t
{
    None,
    NoParts,
    TooManyParts,
    Shape,
};

[[nodiscard]] BodyPartsFault FaultOf(std::span<const BodyPart> parts);

// A sentence for a log or a designer.
[[nodiscard]] std::string_view DescribeBodyPartsFault(BodyPartsFault fault);
