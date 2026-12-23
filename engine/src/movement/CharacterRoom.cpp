#include <movement/CharacterRoom.h>

#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/CapsuleReach.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/CharacterController.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <span>
#include <vector>

namespace
{
    float ShrunkRadius(const CharacterController& shape)
    {
        return std::max(0.0f, shape.Radius - ApertureTolerance::CapsuleRoom);
    }

    struct TurnedShape
    {
        CollisionShape Shape;
        Quatf Rotation = Quatf::Identity();
    };

    TurnedShape ShrunkCapsule(const CharacterController& shape, const Vec3d& up)
    {
        return { CollisionShape::MakeCapsule(ShrunkRadius(shape), CapsuleHalfSegment(shape)), ShortestTurnFromUp(up) };
    }

    TurnedShape Ball(float radius) { return { CollisionShape::MakeSphere(radius) }; }

    // `ignored` has to outlive the query.
    PhysicsQueryFilter SolidAround(std::span<const EntityId> ignored, StaticCollisionSource staticCollision)
    {
        return PhysicsQueryFilter{ .IgnoreEntities = ignored,
                                   .IncludeCharacters = false,
                                   .StaticCollision = staticCollision };
    }

    // How far `swept` goes from `from` along the unit `direction` before it meets something solid, up to `most`.
    float FreeWay(const PhysicsWorld& physics, std::span<const EntityId> ignored, const TurnedShape& swept,
                  const Vec3d& from, const Vec3d& direction, float most, StaticCollisionSource staticCollision)
    {
        if (most <= 0.0f)
            return 0.0f;
        return most
            * PhysicsQueries(physics)
                  .SweepShape(swept.Shape, from, swept.Rotation, direction, most, SolidAround(ignored, staticCollision))
                  .Fraction;
    }

    // Whether `swept` meets nothing on the straight way from `from` to `to`.
    bool HasFreeWayTo(const PhysicsWorld& physics, std::span<const EntityId> ignored, const TurnedShape& swept,
                      const Vec3d& from, const Vec3d& to, StaticCollisionSource staticCollision)
    {
        const Vec3d path = to - from;
        const float length = path.Magnitude();
        return length <= 0.0f
            || FreeWay(physics, ignored, swept, from, path * (1.0f / length), length, staticCollision) >= length;
    }

    // Short of what it meets by the skin a mover keeps.
    float ClearWay(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                   const TurnedShape& swept, const Vec3d& from, const Vec3d& direction, float most,
                   StaticCollisionSource staticCollision)
    {
        const float way = FreeWay(physics, std::span(&entity, 1), swept, from, direction, most, staticCollision);
        return way < most ? std::max(0.0f, way - std::max(0.0f, shape.SkinWidth)) : most;
    }

    // Round a ball of the capsule's radius at `at`: moved along `up` by as much as its feet or head would be in.
    Vec3d StoodUpAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape, const Vec3d& up,
                    const Vec3d& at, StaticCollisionSource around)
    {
        const TurnedShape ball = Ball(ShrunkRadius(shape));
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

    struct RimSide
    {
        Vec3d Outward; // unit, from the opening over the floor beside it
        Vec2d NearestEdgePoint;
        float DistanceToEdge = 0.0f;
    };

    // Finds where a capsule at `centre` can be stood beside an aperture in a floor.
    class FloorRimProbe
    {
    public:
        FloorRimProbe(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                      const ApertureFrame& frame, const Vec3d& up, const Vec3d& centre, StaticCollisionSource around)
            : Physics(physics)
            , Entity(entity)
            , Shape(shape)
            , Frame(frame)
            , Up(up)
            , Around(around)
            , LocalCentre(ApertureCoordinates(frame, centre))
            , StandOff(frame.Normal * (CapsuleStandOff(shape, frame.Normal, up) + std::max(0.0f, shape.SkinWidth)))
            , StartOverOpening(OnPlane(frame, WithinFit(frame, LocalCentre, shape.Radius)) + StandOff)
        {
        }

        [[nodiscard]] std::array<RimSide, 4> Sides() const
        {
            const Vec2d half = Frame.HalfExtents;
            const float alongX = std::clamp(LocalCentre.X, -half.X, half.X);
            const float alongY = std::clamp(LocalCentre.Y, -half.Y, half.Y);
            return { SideAt(Frame.Right, { half.X, alongY }), SideAt(-Frame.Right, { -half.X, alongY }),
                     SideAt(Frame.Up, { alongX, half.Y }), SideAt(-Frame.Up, { alongX, -half.Y }) };
        }

        [[nodiscard]] Vec3d PlaceBeside(const RimSide& side, float distancePastEdge) const
        {
            return OnPlane(Frame, side.NearestEdgePoint) + side.Outward * distancePastEdge + StandOff;
        }

        // Whether the capsule gets there from over the opening without meeting anything, and has floor under it.
        [[nodiscard]] bool CanStandAt(const Vec3d& place) const
        {
            const Vec3d lowered = place - Up * (Shape.SkinWidth + 2.0f * ApertureTolerance::CapsuleRoom);
            const bool hasFloorUnder = !CharacterHasRoomAt(Physics, Entity, Shape, Up, lowered, Around);
            return hasFloorUnder
                && HasFreeWayTo(Physics, std::span(&Entity, 1), ShrunkCapsule(Shape, Up), StartOverOpening, place,
                                Around);
        }

    private:
        [[nodiscard]] RimSide SideAt(const Vec3d& outward, const Vec2d& edge) const
        {
            return { outward, edge, std::hypot(edge.X - LocalCentre.X, edge.Y - LocalCentre.Y) };
        }

        const PhysicsWorld& Physics;
        EntityId Entity;
        const CharacterController& Shape;
        const ApertureFrame& Frame;
        Vec3d Up;
        StaticCollisionSource Around;
        Vec2d LocalCentre;
        Vec3d StandOff;
        Vec3d StartOverOpening;
    };
}

void NearestFirst(std::span<Vec3d> candidates, const Vec3d& centre)
{
    std::ranges::stable_sort(candidates, {},
                             [&](const Vec3d& candidate) { return (candidate - centre).SqrMagnitude(); });
}

bool CharacterHasRoomAt(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                        const Vec3d& up, const Vec3d& centre, StaticCollisionSource staticCollision)
{
    std::vector<EntityId> blocking;
    const TurnedShape capsule = ShrunkCapsule(shape, up);
    PhysicsQueries(physics).OverlapShape(capsule.Shape, centre, capsule.Rotation, blocking,
                                         SolidAround(std::span(&entity, 1), staticCollision));
    return blocking.empty();
}

float CapsuleStandOff(const CharacterController& shape, const Vec3d& normal, const Vec3d& up)
{
    return CapsuleReachAlong(normal, shape.Radius, CapsuleHalfSegment(shape), up);
}

std::optional<Vec3d> RoomToStepOut(const PhysicsWorld& physics, EntityId entity, EntityId within,
                                   const CharacterController& shape, const Vec3d& up, const Vec3d& from,
                                   const Vec3d& place, StaticCollisionSource around)
{
    const Vec3d stood = StoodUpAt(physics, entity, shape, up, place, around);
    if (!CharacterHasRoomAt(physics, entity, shape, up, stood, around))
        return std::nullopt;
    // Narrower than the capsule, which in a low seat is in the ground.
    const TurnedShape passing = Ball(0.5f * ShrunkRadius(shape));
    const std::array ignored{ entity, within };
    return HasFreeWayTo(physics, ignored, passing, from, stood, around) ? std::optional(stood) : std::nullopt;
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
        return physics == nullptr || CharacterHasRoomAt(*physics, entity, shape, up, candidate, around);
    });
    return roomy != candidates.end() ? std::optional(*roomy) : std::nullopt;
}

std::optional<Vec3d> NearestRoomToStandUp(const PhysicsWorld& physics, EntityId entity,
                                          const CharacterController& shape, const ApertureFrame& frame,
                                          const Vec3d& up, const Vec3d& centre, StaticCollisionSource around)
{
    if (CharacterHasRoomAt(physics, entity, shape, up, centre, around))
        return centre;
    const TurnedShape ball = Ball(ShrunkRadius(shape));
    const float halfHeight = CapsuleHalfHeight(shape);
    const float pastThePlane = CapsuleStandOff(shape, frame.Normal, up) + ApertureTolerance::CapsuleRoom
        - ApertureSignedDistance(frame, centre);
    const float out = ClearWay(physics, entity, shape, ball, centre, frame.Normal,
                               std::clamp(pastThePlane, 0.0f, halfHeight), around);
    const Vec3d outside = centre + frame.Normal * out;

    const Vec3d stood = StoodUpAt(physics, entity, shape, up, outside, around);
    if (!CharacterHasRoomAt(physics, entity, shape, up, stood, around))
        return std::nullopt;

    // Standing up under a slope has already moved it nearer the plane, or further.
    const float backToCentre =
        std::max(0.0f, ApertureSignedDistance(frame, stood) - ApertureSignedDistance(frame, centre));
    const Vec3d nearest = stood
        - frame.Normal
            * ClearWay(physics, entity, shape, ShrunkCapsule(shape, up), stood, -frame.Normal, backToCentre, around);
    const bool behindWhereItCameOut =
        ApertureSignedDistance(frame, nearest) < ApertureSignedDistance(frame, centre) - ApertureTolerance::PlaneSide;
    return !behindWhereItCameOut && (nearest - centre).Magnitude() <= halfHeight ? std::optional(nearest)
                                                                                 : std::nullopt;
}

std::optional<Vec3d> NearestRoomOnRim(const PhysicsWorld& physics, EntityId entity, const CharacterController& shape,
                                      const ApertureFrame& frame, const Vec3d& up, const Vec3d& centre,
                                      StaticCollisionSource around)
{
    const FloorRimProbe rim(physics, entity, shape, frame, up, centre, around);
    const float clearOfOpening = shape.Radius + ApertureTolerance::ClearHysteresis + ApertureTolerance::CapsuleFit;
    for (const float distancePastEdge : { clearOfOpening, ApertureTolerance::ExitSeparation })
    {
        std::array<Vec3d, 4> places{};
        std::ranges::transform(rim.Sides(), places.begin(),
                               [&](const RimSide& side) { return rim.PlaceBeside(side, distancePastEdge); });
        NearestFirst(places, centre);
        const auto found = std::ranges::find_if(places, [&](const Vec3d& place) { return rim.CanStandAt(place); });
        if (found != places.end())
            return *found;
    }
    return std::nullopt;
}

std::optional<Vec3d> RoomOnRimSteeredFor(const PhysicsWorld& physics, EntityId entity,
                                         const CharacterController& shape, const ApertureFrame& frame, const Vec3d& up,
                                         const Vec3d& centre, const Vec3d& wishDir, StaticCollisionSource around)
{
    // The cosine of sixty degrees at a full stick, so a diagonal steers for two sides.
    constexpr float leastSteering = 0.5f;
    const Vec2d local = ApertureCoordinates(frame, centre);
    const bool overOpening = std::abs(local.X) <= frame.HalfExtents.X + ApertureTolerance::ExitSeparation
        && std::abs(local.Y) <= frame.HalfExtents.Y + ApertureTolerance::ExitSeparation;
    if (!overOpening)
        return std::nullopt;
    const float touchingDistance = shape.Radius + std::max(0.0f, shape.SkinWidth) + ApertureTolerance::ClearHysteresis;
    const FloorRimProbe rim(physics, entity, shape, frame, up, centre, around);
    const auto steeringTo = [&](const RimSide& side) { return wishDir.Dot(side.Outward); };
    std::array<RimSide, 4> sides = rim.Sides();
    std::ranges::stable_sort(sides, std::greater{}, steeringTo);
    for (const RimSide& side : sides)
    {
        if (steeringTo(side) < leastSteering)
            break;
        if (side.DistanceToEdge > touchingDistance)
            continue;
        // At the lip it touched: standing it clear of the opening would show as a jump.
        const Vec3d place = rim.PlaceBeside(side, ApertureTolerance::ExitSeparation);
        if (rim.CanStandAt(place))
            return place;
    }
    return std::nullopt;
}
