#pragma once

// Someone who stands at the origin, looked at along +Z: legs apart, a torso and a head, a part each.

#include "ContactScene.h"

#include <physics/BodyParts.h>
#include <physics/PhysicsQueries.h>

#include <array>
#include <optional>
#include <vector>

namespace StruckFigure
{
inline constexpr EntityId kStruck{ 40, 1 };
inline constexpr GameplayTagId kLeg{ 11 };
inline constexpr GameplayTagId kTorso{ 12 };
inline constexpr GameplayTagId kHead{ 13 };

// The middle of each, and of the gap between the legs.
inline const Vec3d kLeftLeg(-0.18f, 0.45f, 0.0f);
inline const Vec3d kRightLeg(0.18f, 0.45f, 0.0f);
inline const Vec3d kChest(0.0f, 1.15f, 0.0f);
inline const Vec3d kFace(0.0f, 1.65f, 0.0f);
inline const Vec3d kBetweenTheLegs(0.0f, 0.4f, 0.0f);

inline constexpr float kChestDepth = 0.12f;
inline constexpr float kHeadRadius = 0.12f;
inline const Vec3d kAhead(0.0f, 0.0f, 1.0f);

inline Transform3f At(const Vec3d& position, const Quatf& rotation = Quatf::Identity(), float scale = 1.0f)
{
    return { position, rotation, Vec3d(scale, scale, scale) };
}

inline std::vector<BodyPart> Parts()
{
    const CollisionShape leg = CollisionShape::MakeCapsule(0.08f, 0.35f);
    return {
        { .Shape = leg, .Place = At(kLeftLeg), .Region = kLeg },
        { .Shape = leg, .Place = At(kRightLeg), .Region = kLeg },
        { .Shape = CollisionShape::MakeBox(Vec3d(0.2f, 0.25f, kChestDepth)), .Place = At(kChest), .Region = kTorso },
        { .Shape = CollisionShape::MakeSphere(kHeadRadius), .Place = At(kFace), .Region = kHead },
    };
}

inline std::vector<Transform3f> PlacesOf(const std::vector<BodyPart>& parts)
{
    std::vector<Transform3f> places;
    for (const BodyPart& part : parts)
        places.push_back(part.Place);
    return places;
}

inline PhysicsBodyId AddFigure(PhysicsWorld& world, const Vec3d& position = Vec3d::Zero(),
                               CollisionFilter collision = kShotTargetCollision)
{
    const std::vector<BodyPart> parts = Parts();
    return world.AddBodyOfParts(
        { .Parts = parts, .Position = position, .UserData = PackEntity(kStruck), .Collision = collision });
}

// From five metres in front of `at`.
inline RaycastHit RayAt(const PhysicsWorld& world, const Vec3d& at, const PhysicsQueryFilter& filter = {})
{
    return PhysicsQueries(world).Raycast(at - kAhead * 5.0f, kAhead, 10.0f, filter);
}

inline ShapeSweepHit BallAt(const PhysicsWorld& world, const Vec3d& at, const PhysicsQueryFilter& filter = {})
{
    return PhysicsQueries(world).SweepShape(CollisionShape::MakeSphere(0.02f), at - kAhead * 5.0f, Quatf::Identity(),
                                            kAhead, 10.0f, filter);
}

inline std::vector<EntityId> Touching(const PhysicsWorld& world, const Vec3d& at, float radius,
                                      const PhysicsQueryFilter& filter = {})
{
    std::vector<EntityId> found;
    PhysicsQueries(world).OverlapShape(CollisionShape::MakeSphere(radius), at, Quatf::Identity(), found, filter);
    return found;
}
} // namespace StruckFigure
