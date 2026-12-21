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

    // `ignored` has to outlive the query.
    PhysicsQueryFilter SolidAround(std::span<const EntityId> ignored, StaticCollisionSource staticCollision)
    {
        return PhysicsQueryFilter{ .IgnoreEntities = ignored,
                                   .IncludeCharacters = false,
                                   .StaticCollision = staticCollision };
    }

    // How far `swept` goes from `from` along the unit `direction` before it meets something solid, up to `most`.
    float FreeWay(const PhysicsWorld& physics, std::span<const EntityId> ignored, const CollisionShape& swept,
                  const Vec3d& from, const Vec3d& direction, float most, StaticCollisionSource staticCollision)
    {
        if (most <= 0.0f)
            return 0.0f;
        return most
            * PhysicsQueries(physics)
                  .SweepShape(swept, from, Quatf::Identity(), direction, most, SolidAround(ignored, staticCollision))
                  .Fraction;
    }

    // Whether the capsule CharacterHasRoomAt tests meets nothing on the straight way from `from` to `to`.
    bool CharacterReaches(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                          const Vec3d& from, const Vec3d& to, StaticCollisionSource staticCollision)
    {
        const Vec3d path = to - from;
        const float length = path.Magnitude();
        return FreeWay(physics, std::span(&entity, 1), ShrunkCapsule(shape), from, path * (1.0f / length), length,
                       staticCollision)
            >= length;
    }

    // Short of what it meets by the skin a mover keeps.
    float ClearWay(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                   const CollisionShape& swept, const Vec3d& from, const Vec3d& direction, float most,
                   StaticCollisionSource staticCollision)
    {
        const float way = FreeWay(physics, std::span(&entity, 1), swept, from, direction, most, staticCollision);
        return way < most ? std::max(0.0f, way - std::max(0.0f, shape.SkinWidth)) : most;
    }

    // Round a ball of the capsule's radius at `at`: moved along `up` by as much as its feet or head would be in.
    Vec3d StoodUpAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape, const Vec3d& up,
                    const Vec3d& at, StaticCollisionSource around)
    {
        const CollisionShape ball = CollisionShape::MakeSphere(ShrunkRadius(shape));
        const float toFeetOrHead = CapsuleHalfSegment(shape) + ApertureTolerance::CapsuleRoom;
        const float roomOverhead = ClearWay(physics, entity, shape, ball, at, up, toFeetOrHead, around);
        const float roomUnderfoot = ClearWay(physics, entity, shape, ball, at, -up, toFeetOrHead, around);
        return at + up * (roomOverhead - roomUnderfoot);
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

    // One side of an aperture's edge, in the aperture's plane.
    struct RimSide
    {
        // Unit, away from the opening.
        Vec2d Out;
        // The point of the edge nearest the character.
        Vec2d Edge;
        // From the character's centre out to the edge.
        float Distance = 0.0f;
    };

    // The places a capsule can stand beside an aperture in a floor.
    class Rim
    {
    public:
        Rim(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape, const ApertureFrame& frame,
            const Vec3d& up, const Vec3d& centre, StaticCollisionSource around)
            : Physics(physics)
            , Entity(entity)
            , Shape(shape)
            , Frame(frame)
            , Up(up)
            , Around(around)
            , Lateral(ApertureCoordinates(frame, centre))
            , Lift(frame.Normal * (CapsuleStandOff(shape, frame.Normal, up) + std::max(0.0f, shape.SkinWidth)))
            , Over(OnPlane(frame, WithinFit(frame, Lateral, shape.Radius)) + Lift)
        {
        }

        [[nodiscard]] std::array<RimSide, 4> Sides() const
        {
            const Vec2d half = Frame.HalfExtents;
            const float alongX = std::clamp(Lateral.X, -half.X, half.X);
            const float alongY = std::clamp(Lateral.Y, -half.Y, half.Y);
            return { RimSide{ { 1.0f, 0.0f }, { half.X, alongY }, half.X - Lateral.X },
                     RimSide{ { -1.0f, 0.0f }, { -half.X, alongY }, half.X + Lateral.X },
                     RimSide{ { 0.0f, 1.0f }, { alongX, half.Y }, half.Y - Lateral.Y },
                     RimSide{ { 0.0f, -1.0f }, { alongX, -half.Y }, half.Y + Lateral.Y } };
        }

        // The capsule's centre standing `out` past the side's edge.
        [[nodiscard]] Vec3d PlaceBeside(const RimSide& side, float out) const
        {
            return OnPlane(Frame, { side.Edge.X + side.Out.X * out, side.Edge.Y + side.Out.Y * out }) + Lift;
        }

        // Whether the capsule gets there from over the opening without meeting anything, and has floor under it.
        [[nodiscard]] bool HasRoomAt(const Vec3d& place) const
        {
            const Vec3d lowered = place - Up * (Shape.SkinWidth + 2.0f * ApertureTolerance::CapsuleRoom);
            return CharacterReaches(Physics, Entity, Shape, Over, place, Around)
                && !CharacterHasRoomAt(Physics, Entity, Shape, lowered, Around);
        }

    private:
        const PhysicsWorld& Physics;
        EntityId Entity;
        const CharacterController& Shape;
        const ApertureFrame& Frame;
        Vec3d Up;
        StaticCollisionSource Around;
        Vec2d Lateral;
        Vec3d Lift;
        // The centre standing over the opening, inside where it fits.
        Vec3d Over;
    };
}

void NearestFirst(std::span<Vec3d> candidates, const Vec3d& centre)
{
    std::ranges::stable_sort(candidates, {},
                             [&](const Vec3d& candidate) { return (candidate - centre).SqrMagnitude(); });
}

bool CharacterHasRoomAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                        const Vec3d& centre, StaticCollisionSource staticCollision)
{
    std::vector<EntityId> blocking;
    PhysicsQueries(physics).OverlapShape(ShrunkCapsule(shape), centre, Quatf::Identity(), blocking,
                                         SolidAround(std::span(&entity, 1), staticCollision));
    return blocking.empty();
}

float CapsuleStandOff(const CharacterController& shape, const Vec3d& normal, const Vec3d& up)
{
    return shape.Radius + CapsuleHalfSegment(shape) * std::abs(normal.Dot(up));
}

std::optional<Vec3d> RoomToStepOut(const PhysicsWorld& physics, EntityId entity, EntityId within,
                                   const CharacterController& shape, const Vec3d& up, const Vec3d& from,
                                   const Vec3d& place, StaticCollisionSource around)
{
    const Vec3d stood = StoodUpAt(physics, entity, shape, up, place, around);
    if (!CharacterHasRoomAt(physics, entity, shape, stood, around))
        return std::nullopt;
    // Narrower than the capsule, which in a low seat is in the ground.
    const CollisionShape passing = CollisionShape::MakeSphere(0.5f * ShrunkRadius(shape));
    const std::array ignored{ entity, within };
    const Vec3d path = stood - from;
    const float length = path.Magnitude();
    const bool isClear = length <= 0.0f
        || FreeWay(physics, ignored, passing, from, path * (1.0f / length), length, around) >= length;
    return isClear ? std::optional(stood) : std::nullopt;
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
    const CollisionShape ball = CollisionShape::MakeSphere(ShrunkRadius(shape));
    const float halfHeight = CapsuleHalfHeight(shape);
    const float pastThePlane = CapsuleStandOff(shape, frame.Normal, up) + ApertureTolerance::CapsuleRoom
        - ApertureSignedDistance(frame, centre);
    const float out = ClearWay(physics, entity, shape, ball, centre, frame.Normal,
                               std::clamp(pastThePlane, 0.0f, halfHeight), around);
    const Vec3d outside = centre + frame.Normal * out;

    const Vec3d stood = StoodUpAt(physics, entity, shape, up, outside, around);
    if (!CharacterHasRoomAt(physics, entity, shape, stood, around))
        return std::nullopt;

    const Vec3d nearest = stood
        - frame.Normal * ClearWay(physics, entity, shape, ShrunkCapsule(shape), stood, -frame.Normal, out, around);
    const bool behindWhereItCameOut =
        ApertureSignedDistance(frame, nearest) < ApertureSignedDistance(frame, centre) - ApertureTolerance::PlaneSide;
    return !behindWhereItCameOut && (nearest - centre).Magnitude() <= halfHeight ? std::optional(nearest)
                                                                                 : std::nullopt;
}

std::optional<Vec3d> NearestRoomOnRim(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                                      const ApertureFrame& frame, const Vec3d& up, const Vec3d& centre,
                                      StaticCollisionSource around)
{
    const Rim rim(physics, entity, shape, frame, up, centre, around);
    for (const float out : { shape.Radius + ApertureTolerance::ClearHysteresis + ApertureTolerance::CapsuleFit,
                             ApertureTolerance::ExitSeparation })
    {
        std::array<Vec3d, 4> places{};
        std::ranges::transform(rim.Sides(), places.begin(),
                               [&](const RimSide& side) { return rim.PlaceBeside(side, out); });
        NearestFirst(places, centre);
        const auto found = std::ranges::find_if(places, [&](const Vec3d& place) { return rim.HasRoomAt(place); });
        if (found != places.end())
            return *found;
    }
    return std::nullopt;
}

std::optional<Vec3d> RoomOnRimSteeredFor(const PhysicsWorld& physics, EntityId entity,
                                         const CharacterController& shape, const ApertureFrame& frame, const Vec3d& up,
                                         const Vec3d& centre, const Vec3d& wishDir, StaticCollisionSource around)
{
    // Of a full stick: a side is steered for within sixty degrees, so a diagonal steers for two.
    constexpr float steered = 0.5f;
    const float touching = shape.Radius + std::max(0.0f, shape.SkinWidth) + ApertureTolerance::ClearHysteresis;
    const Rim rim(physics, entity, shape, frame, up, centre, around);
    std::optional<Vec3d> found;
    float most = steered;
    for (const RimSide& side : rim.Sides())
    {
        const float toward = wishDir.Dot(frame.Right * side.Out.X + frame.Up * side.Out.Y);
        if (toward < most || side.Distance > touching)
            continue;
        const Vec3d place = rim.PlaceBeside(side, ApertureTolerance::ExitSeparation);
        if (!rim.HasRoomAt(place))
            continue;
        found = place;
        most = toward;
    }
    return found;
}
