// What slides from a link's near floor on to the floor carried in behind its aperture
// (docs/physics/local-collision.md, "What a set holds").

#include "LinkedRooms.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace
{
using namespace LinkCrossingTest;
using far_places::Facing;
using far_places::Facings;

constexpr Vec3d kBoxHalf(0.2f, 0.2f, 0.2f);

// The rooms' floors, in each door's own axes.
struct Floors
{
    const char* Name;
    // Of the walking surface; the opening reaches from -1.5 to 1.5.
    float Height;
    // Whether the floor goes on under its wall, or ends at the door.
    bool RoomRunsOn;
    bool HallRunsOn;
    // Whether each wall is two brushes too, that meet up the middle of its opening.
    bool JoinedWall = false;
};

constexpr Floors kFloors[] = {
    { "EndAtTheDoor", -1.0f, false, false },
    { "RunOnBehindIt", -1.0f, true, true },
    { "RoomRunsOn", -1.0f, true, false },
    { "HallRunsOn", -1.0f, false, true },
    { "LevelWithTheSill", -1.5f, false, false },
    { "LevelWithTheSillRunOn", -1.5f, true, true },
    { "JoinedWall", -1.0f, false, false, true },
    { "JoinedWallRunOn", -1.0f, true, true, true },
};

struct Slide
{
    // Metres a second across the plane.
    float Speed;
    float Friction;
    // Degrees the box is turned about its own up.
    float Yaw;
    // How far from the plane it starts, so the step that reaches it falls differently.
    float From;
};

struct SlideResult
{
    float Along = 0.0f;
    float Speed = 0.0f;
    float WorstLift = 0.0f;
    float WorstLean = 0.0f;
};

void AddFloor(LinkedRooms& rooms, const Vec3d& door, const Quatf& facing, float height, bool runsOn)
{
    constexpr float halfThickness = 0.25f;
    const float front = -6.0f;
    const float back = runsOn ? 6.0f : 0.0f;
    const Vec3d centre(0.0f, height - halfThickness, (front + back) * 0.5f);
    rooms.AddSolidBox(door + facing.RotateVector(centre), Vec3d(6.0f, halfThickness, (back - front) * 0.5f), facing);
}

void AddJoinedWall(LinkedRooms& rooms, const Vec3d& door, const Quatf& facing)
{
    constexpr Vec3d half(3.0f, 6.0f, 0.25f);
    for (const float side : { -half.X, half.X })
        rooms.AddSolidBox(door + facing.RotateVector(Vec3d(side, 0.0f, half.Z)), half, facing);
}

// Two triangles, as a floor in a set is.
PhysicsBodyId AddUnbrokenFloor(LinkedRooms& rooms, float height)
{
    const Vec3d corners[] = { rooms.InTheRoom(Vec3d(-6.0f, height, -6.0f)), rooms.InTheRoom(Vec3d(-6.0f, height, 6.0f)),
                              rooms.InTheRoom(Vec3d(6.0f, height, 6.0f)), rooms.InTheRoom(Vec3d(6.0f, height, -6.0f)) };
    const Vec3d triangles[] = { corners[0], corners[1], corners[2], corners[0], corners[2], corners[3] };
    BodyDesc floor;
    floor.MeshShape = rooms.Shapes.BuildMesh(triangles).Shape;
    floor.Layer = CollisionLayer::LocalCollision;
    return rooms.Physics.AddBody(floor);
}

// A box slid from in front of the room's door to past its plane, meeting `source`.
SlideResult SlideAcross(LinkedRooms& rooms, StaticCollisionSource source, float floorHeight, const Slide& slide)
{
    const Quatf& facing = rooms.Faces.RoomRotation;
    const Vec3d up = facing.RotateVector(Vec3d::Up());
    const Vec3d ahead = facing.RotateVector(Vec3d::Backward());
    rooms.Physics.SetGravity(up * -9.81f);

    BodyDesc box;
    box.Motion = BodyMotion::Dynamic;
    box.Layer = CollisionLayer::Moving;
    box.Shape = CollisionShape::MakeBox(kBoxHalf);
    box.Position = rooms.InTheRoom(Vec3d(0.13f, floorHeight + kBoxHalf.Y, -slide.From));
    box.Rotation = facing * Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(slide.Yaw));
    box.Friction = slide.Friction;
    box.LinearDamping = 0.0f;
    box.AngularDamping = 0.0f;
    const PhysicsBodyId id = rooms.Physics.AddBody(box);
    rooms.Physics.SetBodyStaticCollision(id, source);
    rooms.Physics.SetLinearVelocity(id, ahead * slide.Speed);

    SlideResult result;
    constexpr float kFarEnough = 1.2f;
    for (int tick = 0; tick < 300 && result.Along < kFarEnough; ++tick)
    {
        rooms.Physics.Step(kDt);
        const BodyTransform pose = rooms.Physics.GetBodyTransform(id);
        const Vec3d from = pose.Position - rooms.RoomDoor;
        result.Along = from.Dot(ahead);
        result.Speed = rooms.Physics.GetLinearVelocity(id).Dot(ahead);
        result.WorstLift = std::max(result.WorstLift, std::abs(from.Dot(up) - floorHeight - kBoxHalf.Y));
        const float upright = std::clamp(pose.Rotation.RotateVector(Vec3d::Up()).Dot(up), -1.0f, 1.0f);
        result.WorstLean = std::max(result.WorstLean, ToDegrees(std::acos(upright)));
    }
    rooms.Physics.RemoveBody(id);
    return result;
}

// Slides the box over the seam and over one unbroken floor, and expects the same of both.
void ExpectSlidesAsOnOneFloor(const Facing& facing, const Vec3d& place, const Floors& floors, const Slide& slide)
{
    SCOPED_TRACE(std::string(facing.Name) + " " + floors.Name + " speed " + std::to_string(slide.Speed) + " friction "
                 + std::to_string(slide.Friction) + " yaw " + std::to_string(slide.Yaw) + " from "
                 + std::to_string(slide.From));
    LinkedRooms linked(facing, place, far_places::HallDoorBeside(place));
    AddFloor(linked, linked.RoomDoor, facing.RoomRotation, floors.Height, floors.RoomRunsOn);
    AddFloor(linked, linked.HallDoor, facing.HallRotation, floors.Height, floors.HallRunsOn);
    if (floors.JoinedWall)
    {
        AddJoinedWall(linked, linked.RoomDoor, facing.RoomRotation);
        AddJoinedWall(linked, linked.HallDoor, facing.HallRotation);
    }
    (void)linked.Sets.BuildPending();
    const std::optional<StaticCollisionSource> set = linked.Sets.Find({ kDoor, DockSide::A });
    ASSERT_TRUE(set.has_value());
    const SlideResult across = SlideAcross(linked, *set, floors.Height, slide);

    LinkedRooms whole(facing, place, far_places::HallDoorBeside(place));
    const StaticCollisionSource oneFloor{ .UsesLocalSet = true, .LocalSet = AddUnbrokenFloor(whole, floors.Height) };
    const SlideResult control = SlideAcross(whole, oneFloor, floors.Height, slide);

    EXPECT_GE(across.Along, 1.2f) << "it stopped at the seam";
    // The solver lets a box settle a millimetre out of true, which a slow frictionless one gathers speed from.
    constexpr float kSettling = 0.03f;
    EXPECT_NEAR(across.Speed, control.Speed, std::max(0.02f * slide.Speed, kSettling));
    EXPECT_LE(across.WorstLift, control.WorstLift + 0.01f);
    EXPECT_LE(across.WorstLean, control.WorstLean + 1.0f) << "it tipped";
}

class LinkFloorSeam : public testing::TestWithParam<Floors>
{
};
INSTANTIATE_TEST_SUITE_P(EveryFloor, LinkFloorSeam, testing::ValuesIn(kFloors),
                         [](const auto& floors) { return std::string(floors.param.Name); });
} // namespace

TEST_P(LinkFloorSeam, ABoxSlidesOverItAsOverOneFloor)
{
    for (const float speed : { 0.5f, 3.0f, 15.0f })
        for (const float friction : { 0.0f, 0.2f })
            for (const float yaw : { 0.0f, 20.0f, 45.0f })
                for (const float from : { 0.5f, 0.513f, 0.531f })
                {
                    // Friction stops the slowest box before it reaches the plane.
                    if (friction > 0.0f && speed < 3.0f)
                        continue;
                    ExpectSlidesAsOnOneFloor(Facings()[0], Vec3d::Zero(), GetParam(), { speed, friction, yaw, from });
                }
}

TEST_P(LinkFloorSeam, ItHoldsAtEveryTiltAndFarFromTheOrigin)
{
    for (const Facing& facing : Facings())
        for (const float metres : { 0.0f, 4000.0f })
            for (int variant = 0; variant < far_places::VariantsAt(metres, 2); ++variant)
                ExpectSlidesAsOnOneFloor(facing, far_places::PlaceOut(metres, variant), GetParam(),
                                         { 3.0f, 0.2f, 20.0f, 0.5f });
}
