// The platformer's orbit camera at a world link: the boom continued through an
// aperture it reaches back into, and the orbit turned by the body's relocation so
// a held stick keeps pushing the way it pushed.

#include <gtest/gtest.h>

#include "../support/LinkedZonesFixture.h"
#include <pawn/OrbitCameraSystem.h>
#include <pawn/OrbitSteeringSystem.h>

#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/SteerAlong.h>
#include <physics/CharacterMover.h>
#include <physics/PhysicsWorld.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>

#include <cmath>
#include <numbers>
#include <span>
#include <vector>

using namespace linked_zones;

namespace
{
    constexpr LinkId kDoor{ 0xe1 };
    constexpr float kQuarter = std::numbers::pi_v<float> * 0.5f;
    constexpr float kHalf = std::numbers::pi_v<float>;

    bool Near(const Vec3d& a, const Vec3d& b, float tolerance = 1e-3f) { return (a - b).Magnitude() < tolerance; }

    // Where the boom ends with nothing but links about.
    Transform3f CameraOnUprightBoom(const Vec3d& pivot, const AimAngles& aim, float distance,
                                    std::span<const ResolvedLink> links)
    {
        const PhysicsWorld empty;
        const SpringArmEnd end = SpringArm{}.Extend(PhysicsQueries(empty), links, nullptr,
                                                    BoomReach(OrbitBoom({}, pivot, aim), distance, pivot), 0.0f);
        return Transform3f{ end.Position, end.Rotation, Vec3d::One() };
    }

    // A link whose room end faces +Z at the origin and whose hall end faces -X at
    // x = 40, `hallYaw` degrees about up from facing -Z.
    std::vector<ResolvedLink> Door(float hallYawDegrees = 90.0f)
    {
        return { MakeResolvedLink(kDoor, At(Vec3d(0.0f, 1.0f, 0.0f), 180.0f),
                                  At(Vec3d(40.0f, 1.0f, 0.0f), hallYawDegrees)) };
    }

    // A body that relocates through a mapping the way a link crossing records it.
    struct Body
    {
        Body()
        {
            Entities.RegisterComponent<RelocationSerial>();
            Entities.RegisterComponent<RelocationTurns>();
            Entities.AddResource<FrameRelocations>();
            Entity = Entities.CreateEntity();
            Entities.AddComponent(Entity, RelocationSerial{});
        }

        void Relocate(const Transform3f& mapping)
        {
            const std::uint32_t serial = ++Entities.TryGet<RelocationSerial>(Entity)->Value;
            Entities.GetResource<FrameRelocations>().Record(FrameRelocation{ .Entity = Entity,
                                                                             .Serial = serial,
                                                                             .Mapping = mapping,
                                                                             .AimTurnInFrame = mapping.Rotation,
                                                                             .Up = Vec3d::Up() });
        }

        World Entities;
        EntityId Entity;
    };
}

TEST(PlatformerOrbitCamera, ABoomWhollyInFrontOfAnApertureIsTheOrdinaryOrbit)
{
    const std::vector<ResolvedLink> links = Door();
    const Vec3d pivot(0.0f, 1.0f, 10.0f);
    const Transform3f linked = CameraOnUprightBoom(pivot, { kHalf, 0.0f }, 6.0f, links);
    const Transform3f plain = CameraOnUprightBoom(pivot, { kHalf, 0.0f }, 6.0f, {});
    EXPECT_TRUE(Near(linked.Position, plain.Position));
    EXPECT_TRUE(Near(linked.Position, Vec3d(0.0f, 1.0f, 4.0f))) << "the camera behind the pivot, short of the plane";
    EXPECT_TRUE(linked.Rotation.NearlyEquals(plain.Rotation, 1e-5f));
}

TEST(PlatformerOrbitCamera, ABoomStopsShortOfAWallAndNotAtACharacter)
{
    PhysicsWorld physics;
    BodyDesc wall;
    wall.Shape = CollisionShape::MakeBox(Vec3d(4.0f, 4.0f, 0.25f));
    wall.Position = Vec3d(0.0f, 1.0f, 3.25f);
    wall.Motion = BodyMotion::Static;
    wall.Layer = CollisionLayer::Static;
    ASSERT_TRUE(physics.AddBody(wall).IsValid());
    const Vec3d pivot(0.0f, 1.0f, 0.0f);
    const CharacterMover bystander(physics, CharacterMoverConfig{}, Vec3d(0.0f, 1.0f, 1.5f));
    const auto eyeOf = [&](const SpringArmReach& reach) {
        return SpringArm{}.Extend(PhysicsQueries(physics), {}, nullptr, reach, 0.0f).Position;
    };
    SpringArmReach reach = BoomReach(OrbitBoom({}, pivot, { 0.0f, 0.0f }), 6.0f, pivot);
    EXPECT_NEAR(eyeOf(reach).Z, 2.8f, 1e-2f) << "the ball's radius off the wall's face at 3";
    reach.Filter.IncludeCharacters = true;
    EXPECT_LT(eyeOf(reach).Z, 1.5f) << "the bystander is there to be met";
}

TEST(PlatformerOrbitCamera, ABoomReachingBackThroughAnApertureStandsTheCameraOnItsFarSide)
{
    const std::vector<ResolvedLink> links = Door();
    // 2 m in front of the room's aperture, whose front is +Z.
    const Vec3d pivot(0.0f, 1.0f, 2.0f);
    const Transform3f away = CameraOnUprightBoom(pivot, { 0.0f, 0.0f }, 6.0f, links);
    EXPECT_TRUE(Near(away.Position, Vec3d(0.0f, 1.0f, 8.0f))) << "a boom pointing away from the plane never crosses it";
    // Turned about, the boom runs back along -Z: into the room's aperture at 2 m, out of the hall's for 4.
    const Transform3f facingIn = CameraOnUprightBoom(pivot, { kHalf, 0.0f }, 6.0f, links);
    EXPECT_TRUE(Near(facingIn.Position, Vec3d(36.0f, 1.0f, 0.0f)));
    const Vec3d looking = facingIn.Rotation.RotateVector(Vec3d::Forward());
    EXPECT_TRUE(Near(looking, Vec3d(1.0f, 0.0f, 0.0f))) << "looking back through the hall's aperture at the pivot";
}

TEST(PlatformerOrbitCamera, AOneWayLinkStillCarriesTheBoomBothWays)
{
    std::vector<ResolvedLink> links = Door();
    links[0].Directions = DockDirectionBToA;
    const Transform3f pose = CameraOnUprightBoom(Vec3d(0.0f, 1.0f, 2.0f), { kHalf, 0.0f }, 6.0f, links);
    EXPECT_TRUE(Near(pose.Position, Vec3d(36.0f, 1.0f, 0.0f))) << "a camera is not a traveller";
}

TEST(PlatformerOrbitCamera, APawnCrossingWithTheStickHeldKeepsRunningTheWayItRan)
{
    const std::vector<ResolvedLink> links = Door();
    const ResolvedLink& door = links[0];
    Body body;
    OrbitCameraState orbit;
    orbit.Pitch = 0.0f;
    FollowRelocations(orbit, body.Entities, body.Entity);

    // The orbit at yaw zero looks along -Z, so up on the stick runs into the room's aperture.
    const auto wish = [&] {
        MovementIntent intent;
        SteerAlong(intent, SteeringAimOf(orbit), Vec2d{ 0.0f, 1.0f });
        return intent.WishDir;
    };
    const Vec3d before = wish();
    ASSERT_TRUE(Near(before, Vec3d(0.0f, 0.0f, -1.0f)));
    const Vec3d crossedAt(0.0f, 1.0f, -0.2f);
    const Transform3f cameraBefore = CameraOnUprightBoom(Vec3d(0.0f, 1.0f, 0.3f), { orbit.Yaw, 0.0f }, 6.0f, links);

    body.Relocate(door.AToB);
    FollowRelocations(orbit, body.Entities, body.Entity);
    const Vec3d after = wish();
    EXPECT_TRUE(Near(after, door.AToB.Rotation.RotateVector(before)));
    EXPECT_TRUE(Near(after, Vec3d(-1.0f, 0.0f, 0.0f))) << "on, away from the hall's aperture";

    // Drawn across: the boom reaches back through the hall's aperture to where the camera was.
    const Vec3d pivotAfter = door.AToB.TransformPoint(crossedAt);
    const Transform3f cameraAfter = CameraOnUprightBoom(pivotAfter, { orbit.Yaw, 0.0f }, 6.0f, links);
    EXPECT_TRUE(Near(cameraAfter.Position, cameraBefore.Position + Vec3d(0.0f, 0.0f, -0.5f)))
        << "it moved with the pawn and did not jump to the hall";
    EXPECT_TRUE(Near(cameraAfter.Rotation.RotateVector(Vec3d::Forward()),
                     cameraBefore.Rotation.RotateVector(Vec3d::Forward())))
        << "looking the way it looked, through the room's aperture";

    // Still drawn on the room's side, the boom uses the yaw the drawn pose was in.
    EXPECT_FLOAT_EQ(DrawnOrbitAim(orbit, orbit.FollowedSerial - 1).Yaw, 0.0f);
    EXPECT_FLOAT_EQ(DrawnOrbitAim(orbit, orbit.FollowedSerial).Yaw, orbit.Yaw);
}

TEST(PlatformerOrbitCamera, TheOrbitTakesAQuarterTurnAndAHalfTurn)
{
    Body body;
    OrbitCameraState orbit;
    orbit.Yaw = 0.3f;
    FollowRelocations(orbit, body.Entities, body.Entity);

    const std::vector<ResolvedLink> quarter = Door(90.0f);
    body.Relocate(quarter[0].AToB);
    FollowRelocations(orbit, body.Entities, body.Entity);
    EXPECT_NEAR(std::remainder(orbit.Yaw - 0.3f - YawOfRotation(quarter[0].AToB.Rotation), 2.0f * kHalf), 0.0f,
                1e-4f);
    EXPECT_NEAR(std::abs(std::remainder(orbit.Yaw - 0.3f, 2.0f * kHalf)), kQuarter, 1e-4f);

    body.Entities.GetResource<FrameRelocations>().Clear();
    const float turned = orbit.Yaw;
    const std::vector<ResolvedLink> half = Door(0.0f);
    body.Relocate(half[0].AToB);
    FollowRelocations(orbit, body.Entities, body.Entity);
    EXPECT_NEAR(std::abs(std::remainder(orbit.Yaw - turned, 2.0f * kHalf)), 0.0f, 1e-4f)
        << "two apertures facing opposite ways carry straight on";

    body.Entities.GetResource<FrameRelocations>().Clear();
    const std::vector<ResolvedLink> back = Door(180.0f);
    body.Relocate(back[0].AToB);
    FollowRelocations(orbit, body.Entities, body.Entity);
    EXPECT_NEAR(std::abs(std::remainder(orbit.Yaw - turned, 2.0f * kHalf)), kHalf, 1e-4f)
        << "two apertures facing the same way turn the orbit about";
    FollowRelocations(orbit, body.Entities, body.Entity);
    EXPECT_NEAR(std::abs(std::remainder(orbit.Yaw - turned, 2.0f * kHalf)), kHalf, 1e-4f) << "a turn is taken once";
}

TEST(PlatformerOrbitCamera, TheTurnIsReadFromTheBodysRingWhenItCarriesOne)
{
    Body body;
    OrbitCameraState orbit;
    const float pitch = orbit.Pitch;
    FollowRelocations(orbit, body.Entities, body.Entity);
    RelocationTurns turns;
    const Quatf forAim = Quatf::FromAxisAngle(Vec3d::Up(), kQuarter);
    const Quatf whole = Quatf::FromAxisAngle(Vec3d::Right(), kQuarter) * forAim;
    RecordRelocationTurn(turns, 1, { .Rotation = whole, .AimTurnInFrame = forAim });
    body.Entities.AddComponent(body.Entity, turns);
    body.Entities.TryGet<RelocationSerial>(body.Entity)->Value = 1;
    FollowRelocations(orbit, body.Entities, body.Entity);
    EXPECT_EQ(orbit.Pitch, pitch);
    EXPECT_NEAR(orbit.Yaw, kQuarter, 1e-5f) << "a reconcile's relocation is in the ring, not the frame's record";
}

// Out of a wall from a floor: what the orbit looked at through the opening it still looks at.
TEST(PlatformerOrbitCamera, ATiltedCrossingTurnsTheOrbitsPitchAsWellAsItsYaw)
{
    Body body;
    OrbitCameraState orbit;
    orbit.Yaw = 0.3f;
    orbit.Pitch = -1.0f;
    FollowRelocations(orbit, body.Entities, body.Entity);
    const auto looking = [](const AimAngles& aim) {
        return Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f).RotateVector(Vec3d::Forward());
    };
    const Vec3d before = looking({ orbit.Yaw, orbit.Pitch });
    const Quatf floorToWall = Quatf::FromAxisAngle(Vec3d::Right(), 1.0f);
    body.Relocate(Transform3f{ Vec3d(5.0f, 0.0f, 0.0f), floorToWall, Vec3d::One() });
    FollowRelocations(orbit, body.Entities, body.Entity);

    const AimAngles across = DrawnOrbitAim(orbit, orbit.FollowedSerial);
    EXPECT_LT((looking(across) - floorToWall.RotateVector(before)).Magnitude(), 1e-4f);
    EXPECT_GT(across.Pitch, -0.5f);
    EXPECT_LT((looking(DrawnOrbitAim(orbit, orbit.FollowedSerial - 1)) - before).Magnitude(), 1e-4f)
        << "still drawn before the plane";

    // A correction that takes the crossing back takes back both turns.
    body.Entities.TryGet<RelocationSerial>(body.Entity)->Value = 0;
    FollowRelocations(orbit, body.Entities, body.Entity);
    EXPECT_LT((looking({ orbit.Yaw, orbit.Pitch }) - before).Magnitude(), 1e-4f);
}

TEST(PlatformerOrbitCamera, ANewBodyStartsFromItsOwnSerial)
{
    Body body;
    OrbitCameraState orbit;
    orbit.Yaw = 0.5f;
    body.Relocate(Door()[0].AToB);
    FollowRelocations(orbit, body.Entities, body.Entity);
    EXPECT_FLOAT_EQ(orbit.Yaw, 0.5f) << "what the body did before the orbit followed it turns nothing";
}
