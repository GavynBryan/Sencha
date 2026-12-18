#include <movement/CharacterRoom.h>

#include <math/geometry/3d/ApertureFrame.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/CharacterController.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace
{
    float ShrunkRadius(const CharacterController& shape)
    {
        return std::max(0.0f, shape.Radius - ApertureTolerance::CapsuleRoom);
    }

    CollisionShape ShrunkCapsule(const CharacterController& shape)
    {
        return CollisionShape::MakeCapsule(ShrunkRadius(shape), CapsuleHalfSegment(shape));
    }

    PhysicsQueryFilter SolidAround(const EntityId& entity, StaticCollisionSource staticCollision)
    {
        return PhysicsQueryFilter{ .IgnoreEntities = std::span(&entity, 1),
                                   .IncludeCharacters = false,
                                   .StaticCollision = staticCollision };
    }

    // How far `swept` goes from `from` along the unit `direction` before it meets something solid, up to `most`.
    float FreeWay(const PhysicsWorld& physics, EntityId entity, const CollisionShape& swept, const Vec3d& from,
                  const Vec3d& direction, float most, StaticCollisionSource staticCollision)
    {
        if (most <= 0.0f)
            return 0.0f;
        return most
            * PhysicsQueries(physics)
                  .SweepShape(swept, from, Quatf::Identity(), direction, most, SolidAround(entity, staticCollision))
                  .Fraction;
    }

    // Whether the capsule CharacterHasRoomAt tests meets nothing on the straight way from `from` to `to`.
    bool CharacterReaches(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                          const Vec3d& from, const Vec3d& to, StaticCollisionSource staticCollision)
    {
        const Vec3d path = to - from;
        const float length = path.Magnitude();
        return FreeWay(physics, entity, ShrunkCapsule(shape), from, path * (1.0f / length), length, staticCollision)
            >= length;
    }

    Vec3d OnPlane(const ApertureFrame& frame, const Vec2d& at)
    {
        return frame.Origin + frame.Right * at.X + frame.Up * at.Y;
    }

    // The nearest point in the plane to `at` where the capsule's centre may pass.
    Vec2d WithinFit(const ApertureFrame& frame, const Vec2d& at, float radius)
    {
        const float fitX = std::max(0.0f, frame.HalfExtents.X + CapsuleFitTolerance(radius));
        const float fitY = std::max(0.0f, frame.HalfExtents.Y + CapsuleFitTolerance(radius));
        return Vec2d{ std::clamp(at.X, -fitX, fitX), std::clamp(at.Y, -fitY, fitY) };
    }

    // How far the capsule's centre stands off a plane it touches, its axis along `up`.
    float CapsuleStandOff(const CharacterController& shape, const Vec3d& normal, const Vec3d& up)
    {
        return shape.Radius + CapsuleHalfSegment(shape) * std::abs(normal.Dot(up));
    }

    void NearestFirst(std::span<Vec3d> candidates, const Vec3d& centre)
    {
        std::ranges::stable_sort(candidates, {},
                                 [&](const Vec3d& candidate) { return (candidate - centre).SqrMagnitude(); });
    }
}

bool CharacterHasRoomAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                        const Vec3d& centre, StaticCollisionSource staticCollision)
{
    std::vector<EntityId> blocking;
    PhysicsQueries(physics).OverlapShape(ShrunkCapsule(shape), centre, Quatf::Identity(), blocking,
                                         SolidAround(entity, staticCollision));
    return blocking.empty();
}

std::optional<Vec3d> NearestRoomInFront(const PhysicsWorld* physics, EntityId entity,
                                        const CharacterController& shape, const ApertureFrame& frame,
                                        const Vec3d& up, const Vec3d& centre, StaticCollisionSource around)
{
    const Vec2d lateral = ApertureCoordinates(frame, centre);
    const float clear = CapsuleStandOff(shape, frame.Normal, up);
    std::array<Vec3d, 8> candidates{};
    std::size_t count = 0;
    for (const Vec2d& at : { lateral, WithinFit(frame, lateral, shape.Radius) })
        for (const float out : { ApertureTolerance::ExitSeparation, clear * 0.5f, clear,
                                 clear + ApertureTolerance::ClearHysteresis })
            candidates[count++] = OnPlane(frame, at) + frame.Normal * out;
    NearestFirst(candidates, centre);
    const auto roomy = std::ranges::find_if(candidates, [&](const Vec3d& candidate) {
        return physics == nullptr || CharacterHasRoomAt(*physics, entity, shape, candidate, around);
    });
    return roomy != candidates.end() ? std::optional(*roomy) : std::nullopt;
}

std::optional<Vec3d> NearestRoomToStandUp(const PhysicsWorld& physics, EntityId entity,
                                          const CharacterController& shape, const ApertureFrame& frame,
                                          const Vec3d& up, const Vec3d& centre, StaticCollisionSource around)
{
    if (CharacterHasRoomAt(physics, entity, shape, centre, around))
        return centre;
    // Short of what it meets by the skin a mover keeps.
    const auto clearWay = [&](const CollisionShape& swept, const Vec3d& from, const Vec3d& direction, float most) {
        const float way = FreeWay(physics, entity, swept, from, direction, most, around);
        return way < most ? std::max(0.0f, way - std::max(0.0f, shape.SkinWidth)) : most;
    };
    const CollisionShape ball = CollisionShape::MakeSphere(ShrunkRadius(shape));
    const float halfHeight = CapsuleHalfSegment(shape) + shape.Radius;
    const float pastThePlane = CapsuleStandOff(shape, frame.Normal, up) + ApertureTolerance::CapsuleRoom
        - ApertureSignedDistance(frame, centre);
    const float out = clearWay(ball, centre, frame.Normal, std::clamp(pastThePlane, 0.0f, halfHeight));
    const Vec3d outside = centre + frame.Normal * out;

    const float toFeetOrHead = CapsuleHalfSegment(shape) + ApertureTolerance::CapsuleRoom;
    const float roomOverhead = clearWay(ball, outside, up, toFeetOrHead);
    const float roomUnderfoot = clearWay(ball, outside, -up, toFeetOrHead);
    const Vec3d stood = outside + up * (roomOverhead - roomUnderfoot);
    if (!CharacterHasRoomAt(physics, entity, shape, stood, around))
        return std::nullopt;

    const Vec3d nearest = stood - frame.Normal * clearWay(ShrunkCapsule(shape), stood, -frame.Normal, out);
    const bool behindWhereItCameOut =
        ApertureSignedDistance(frame, nearest) < ApertureSignedDistance(frame, centre) - ApertureTolerance::PlaneSide;
    return !behindWhereItCameOut && (nearest - centre).Magnitude() <= halfHeight ? std::optional(nearest)
                                                                                 : std::nullopt;
}

std::optional<Vec3d> NearestRoomOnRim(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                                      const ApertureFrame& frame, const Vec3d& up, const Vec3d& centre,
                                      StaticCollisionSource around)
{
    const Vec2d lateral = ApertureCoordinates(frame, centre);
    const Vec3d lift = frame.Normal * (CapsuleStandOff(shape, frame.Normal, up) + std::max(0.0f, shape.SkinWidth));
    const Vec3d over = OnPlane(frame, WithinFit(frame, lateral, shape.Radius)) + lift;
    const auto reachableFromOver = [&](const Vec3d& pose) {
        return CharacterReaches(physics, entity, shape, over, pose, around);
    };
    const auto hasFloorUnder = [&](const Vec3d& pose) {
        return !CharacterHasRoomAt(physics, entity, shape,
                                   pose - up * (shape.SkinWidth + 2.0f * ApertureTolerance::CapsuleRoom), around);
    };
    const Vec2d half = frame.HalfExtents;
    const float alongX = std::clamp(lateral.X, -half.X, half.X);
    const float alongY = std::clamp(lateral.Y, -half.Y, half.Y);
    for (const float out : { shape.Radius + ApertureTolerance::ClearHysteresis + ApertureTolerance::CapsuleFit,
                             ApertureTolerance::ExitSeparation })
    {
        std::array<Vec3d, 4> sides{ OnPlane(frame, { half.X + out, alongY }) + lift,
                                    OnPlane(frame, { -half.X - out, alongY }) + lift,
                                    OnPlane(frame, { alongX, half.Y + out }) + lift,
                                    OnPlane(frame, { alongX, -half.Y - out }) + lift };
        NearestFirst(sides, centre);
        const auto found = std::ranges::find_if(
            sides, [&](const Vec3d& pose) { return reachableFromOver(pose) && hasFloorUnder(pose); });
        if (found != sides.end())
            return *found;
    }
    return std::nullopt;
}
