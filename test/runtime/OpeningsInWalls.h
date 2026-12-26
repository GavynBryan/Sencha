#pragma once

// Two zones, the room and the hall, joined by a link. Each of its openings is set flat on a wall, a floor or a ceiling
// of its own, and somebody holds something out in front of them there. Places are in an opening's own axes: +Z goes in
// behind its plane.

#include "../support/BoxTriangles.h"
#include "BoltThroughLink.h"

#include <logic/PhysicsAuthoredQueries.h>
#include <zone/CrossingAdmission.h>
#include <zone/OwnedRay.h>

#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace openings_in_walls
{
using namespace bolt_through_link;

enum class WallMadeOf : std::uint8_t
{
    ABox,
    // As a zone's cooked collision is: a closed surface with nothing inside.
    AMesh,
};

struct OpeningPair
{
    std::string Name;
    Quatf Room = Quatf::Identity();
    Quatf Hall = Quatf::Identity();
    LinkGravity Gravity = LinkGravity::Preserved;
};

inline Quatf Turned(float pitchDegrees, float yawDegrees)
{
    return Quatf::FromPitchYawRollDegrees(Vec3d(pitchDegrees, yawDegrees, 0.0f));
}

inline std::vector<OpeningPair> EveryPairOfOpenings()
{
    // An end faces -Z unless it is turned.
    const Quatf wall = Turned(0.0f, 90.0f);
    const Quatf floor = Turned(90.0f, 0.0f);
    const Quatf ceiling = Turned(-90.0f, 0.0f);
    std::vector<OpeningPair> pairs;
    for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
    {
        const std::string how = gravity == LinkGravity::Carried ? ", gravity carried" : ", gravity preserved";
        pairs.push_back({ "wall to wall" + how, Quatf::Identity(), wall, gravity });
        pairs.push_back({ "wall to floor" + how, Quatf::Identity(), floor, gravity });
        pairs.push_back({ "floor to wall" + how, floor, wall, gravity });
        pairs.push_back({ "ceiling to floor" + how, ceiling, floor, gravity });
        pairs.push_back({ "wall to ceiling" + how, Quatf::Identity(), ceiling, gravity });
    }
    return pairs;
}

inline constexpr float kGunLength = 1.2f;
// How deep a gun reaches past an opening that its owner stands this near.
constexpr float GunsReachFrom(float ownersDistance) { return kGunLength - ownersDistance; }
inline const Vec3d kIn(0.0f, 0.0f, 1.0f);
inline const Vec3d kOut(0.0f, 0.0f, -1.0f);

struct OpeningsInWalls : BoltThroughLink
{
    explicit OpeningsInWalls(const OpeningPair& pair = {}, WallMadeOf wall = WallMadeOf::ABox,
                             std::uint32_t directions = DockDirectionBoth)
        : BoltThroughLink({ Vec3d(0.0f, 1.0f, 0.0f), pair.Room, Vec3d::One() },
                          { Vec3d(40.0f, 1.0f, 0.0f), pair.Hall, Vec3d::One() }, DoorCollision::Met, kDt, pair.Gravity,
                          directions)
        , RoomDoor{ Vec3d(0.0f, 1.0f, 0.0f), pair.Room, Vec3d::One() }
        , HallDoor{ Vec3d(40.0f, 1.0f, 0.0f), pair.Hall, Vec3d::One() }
        , RoomWall(WallBehind(RoomDoor, wall))
        , HallWall(WallBehind(HallDoor, wall))
        , RoomTarget(TargetBefore(RoomDoor))
        , HallTarget(TargetBefore(HallDoor))
    {
        BuildSets();
        Shape(0.0f);
        Stand(RoomDoor, 1.0f);
    }

    void Shape(float radius, float speed = 10.0f, float gravityScale = 0.0f)
    {
        Bolt([=](Projectile& projectile) {
            projectile.Radius = radius;
            projectile.Speed = speed;
            projectile.GravityScale = gravityScale;
        });
    }

    EntityId WallBehind(const Transform3f& door, WallMadeOf wall)
    {
        const Vec3d half(6.0f, 6.0f, 0.25f);
        const Vec3d centre = door.TransformPoint(Vec3d(0.0f, 0.0f, half.Z));
        if (wall == WallMadeOf::ABox)
            return Box(centre, half, door.Rotation);
        const EntityId entity = Entities().CreateEntity(PersistentStoragePartition);
        std::vector<Triangle3d> triangles;
        AppendBox(triangles, -half, half, true);
        std::vector<Vec3d> corners;
        for (const Triangle3d& triangle : triangles)
            corners.insert(corners.end(), { triangle.V0, triangle.V1, triangle.V2 });
        BodyDesc body;
        body.MeshShape = CollisionShapes.BuildMesh(corners).Shape;
        body.Position = centre;
        body.Rotation = door.Rotation;
        body.Layer = CollisionLayer::Static;
        body.UserData = PackEntity(entity);
        EXPECT_TRUE(Physics.AddBody(body).IsValid());
        return entity;
    }

    static constexpr float kTargetFace = 5.0f;
    static constexpr float kTargetHalf = 2.0f;
    EntityId TargetBefore(const Transform3f& door)
    {
        constexpr float kHalfThick = 0.25f;
        return Box(door.TransformPoint(Vec3d(0.0f, 0.0f, -kTargetFace - kHalfThick)),
                   Vec3d(kTargetHalf, kTargetHalf, kHalfThick), door.Rotation);
    }

    // The middle of the shooter `ahead` metres in front of a door, facing the way the door's own axes do.
    void Stand(const Transform3f& door, float ahead, const Vec3d& aside = Vec3d::Zero())
    {
        PlaceEntity(Shooter, { door.TransformPoint(aside + kOut * ahead), door.Rotation, Vec3d::One() });
    }

    Transform3f ShooterPose() { return std::as_const(Entities()).TryGet<WorldTransform>(Shooter)->Value; }
    Vec3d Muzzle(const Vec3d& held) { return ShooterPose().TransformPoint(held); }
    Vec3d Toward(const Vec3d& aim) { return ShooterPose().Rotation.RotateVector(aim); }

    const ResolvedLink& Door() { return *Zones.Links().Find(kDoor); }
    RayStart Start(const Vec3d& origin, const Vec3d& direction)
    {
        return RayStartFromOwner(Entities(), Shooter, origin, direction, &Sets);
    }
    EntityId Fire(const Vec3d& held, const Vec3d& aim) { return Launch(Muzzle(held), Shooter, Toward(aim)); }
    std::optional<PhysicsTraceAnswer> Trace(const Vec3d& held, const Vec3d& aim,
                                            TraceTriggers triggers = TraceTriggers::All)
    {
        return PhysicsQueryOperations(Physics, Entities(), &Sets)
            .Trace(Muzzle(held), Toward(aim), 30.0f, Shooter, std::nullopt, triggers);
    }

    // As a character goes through: whole, when its middle passes the plane.
    void GoThrough(DockSide entered)
    {
        const CrossingEnd end = CrossingEndOf(EndOf(Door(), entered));
        ASSERT_EQ(RelocateThroughLink(Entities(), Shooter, RelocationThrough(Entities(), Door(), entered), end, {}).Outcome,
                  RelocationOutcome::Relocated);
    }
    void Walk(const Vec3d& by)
    {
        Transform3f pose = ShooterPose();
        pose.Position += Toward(by);
        PlaceEntity(Shooter, pose);
    }

    // What each shot that stopped has struck, in the order they stopped.
    void TickCounting(std::vector<EntityId>& struck, int ticks = 1)
    {
        for (int tick = 0; tick < ticks; ++tick)
        {
            Tick();
            for (const ProjectileStop& stop : Entities().GetResource<ProjectileStops>().Entries)
                struck.push_back(TargetWhoseFaceHolds(stop.Point));
        }
    }
    // None for a point on neither.
    EntityId TargetWhoseFaceHolds(const Vec3d& point)
    {
        constexpr float kAsNearAsAShotWithARadiusStops = 0.2f;
        for (const auto& [door, target] : { std::pair{ RoomDoor, RoomTarget }, std::pair{ HallDoor, HallTarget } })
        {
            const Vec3d local = door.Rotation.Conjugate().RotateVector(point - door.Position);
            if (std::abs(local.Z + kTargetFace) < kAsNearAsAShotWithARadiusStops && std::abs(local.X) < kTargetHalf
                && std::abs(local.Y) < kTargetHalf)
                return target;
        }
        return {};
    }

    Transform3f RoomDoor;
    Transform3f HallDoor;
    EntityId RoomWall;
    EntityId HallWall;
    EntityId RoomTarget;
    EntityId HallTarget;
};
} // namespace openings_in_walls
