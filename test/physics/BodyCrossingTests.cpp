// Dynamic bodies through a link (docs/zone/links.md, "Bodies").

#include "../support/TurnedUps.h"
#include "LinkedRooms.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

namespace
{
using namespace LinkCrossingTest;
using far_places::Facing;
using far_places::Facings;

constexpr Vec3d kCrateHalf(0.2f, 0.2f, 0.2f);
constexpr float kNear[] = { 0.0f, 4000.0f };

const Facing& FacingNamed(std::string_view name)
{
    return *std::ranges::find_if(Facings(), [&](const Facing& facing) { return facing.Name == name; });
}

struct Crates : LinkedRooms
{
    explicit Crates(const Facing& facing, const Vec3d& place = Vec3d::Zero(),
                    std::uint32_t directions = DockDirectionBoth, LinkGravity gravity = LinkGravity::Preserved)
        : LinkedRooms(facing, place, far_places::HallDoorBeside(place), directions, gravity)
    {
    }

    // At `local` in the room's own axes, moving at `velocity` in them.
    EntityId Crate(const Vec3d& local, const Vec3d& velocity, float gravityScale = 0.0f,
                   const Vec3d& half = kCrateHalf)
    {
        RigidBody body;
        body.Motion = BodyMotion::Dynamic;
        body.Mass = 10.0f;
        body.GravityScale = gravityScale;
        body.LinearDamping = 0.0f;
        body.AngularDamping = 0.0f;
        body.LinearVelocity = Faces.RoomRotation.RotateVector(velocity);
        return Body(CollisionShape::MakeBox(half), { InTheRoom(local), Faces.RoomRotation, Vec3d::One() }, body, kRoom);
    }

    void Step(int ticks)
    {
        for (int tick = 0; tick < ticks; ++tick)
            StepBodies();
    }

    // Under each door, to who stands in front of it as it hangs on a wall.
    void AddFloors()
    {
        const Vec3d centre(0.0f, -1.25f, -2.0f);
        const Vec3d floorHalf(3.0f, 0.25f, 2.0f);
        AddSolidBox(InTheRoom(centre), floorHalf, Faces.RoomRotation);
        AddSolidBox(InTheHall(centre), floorHalf, Faces.HallRotation);
    }

    // From the hall's door in its own axes.
    Vec3d SeenFromTheHallDoor(const Vec3d& place) const
    {
        return Faces.HallRotation.Conjugate().RotateVector(place - HallDoor);
    }
    GravityFrame FrameOfBody(EntityId crate) { return GravityFrameOf(Runtime.Entities(), crate); }
    Vec3d UpOfBody(EntityId crate) { return Physics.GetUp(BodyOf(crate)); }

    float InFrontOfTheRoomDoor(EntityId crate) { return ApertureSignedDistance(Door().FrameA, Centre(crate)); }
    float InFrontOfTheHallDoor(EntityId crate) { return ApertureSignedDistance(Door().FrameB, Centre(crate)); }
};
} // namespace

// Without gravity it goes on as if the two rooms were one, whatever the link turns.
TEST(BodyCrossing, AThrownCrateGoesOnWhereTheMappingPutsIt)
{
    for (const Facing& facing : Facings())
        for (const float metres : kNear)
            for (const float speed : { 0.7f, 6.0f, 30.0f })
            {
                SCOPED_TRACE(std::string(facing.Name) + " " + std::to_string(metres) + " m out at "
                             + std::to_string(speed));
                const Vec3d place = far_places::PlaceOut(metres, 0);
                Crates rooms(facing, place);
                const Vec3d velocity(0.1f * speed, 0.0f, speed);
                const Vec3d start(-0.1f, 0.2f, -0.6f);
                const EntityId crate = rooms.Crate(start, velocity);
                int ticks = 0;
                while (rooms.Crossed() == 0 && ticks < 120)
                {
                    rooms.Step(1);
                    ++ticks;
                }
                ASSERT_EQ(rooms.Crossed(), 1u);
                rooms.Step(5);
                ticks += 5;

                const Transform3f& through = rooms.Door().AToB;
                const Vec3d flown = start + velocity * (kDt * static_cast<float>(ticks));
                const Vec3d expected = through.TransformPoint(rooms.InTheRoom(flown));
                EXPECT_NEAR(Vec3d::Distance(rooms.Centre(crate), expected), 0.0f, metres == 0.0f ? 2e-3f : 2e-2f);
                const Vec3d turned = through.Rotation.RotateVector(facing.RoomRotation.RotateVector(velocity));
                EXPECT_NEAR((rooms.VelocityOf(crate) - turned).Magnitude(), 0.0f, 1e-2f * speed);
                EXPECT_EQ(rooms.Crossings(crate), 1u);
                EXPECT_EQ(rooms.Runtime.Entities().GetEntityPartition(crate), rooms.PartitionOf(kHall));
            }
}

TEST(BodyCrossing, ASpinKeepsItsSpeedAndTurnsWithTheLink)
{
    Crates rooms(FacingNamed("FloorToWall"));
    const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.6f), Vec3d(0.0f, 0.0f, 3.0f));
    const Vec3d spin(1.0f, 4.0f, -2.0f);
    rooms.Runtime.Entities().TryGet<RigidBody>(crate)->AngularVelocity = spin;
    rooms.Step(30);
    ASSERT_EQ(rooms.Crossed(), 1u);
    const Vec3d turned = rooms.Door().AToB.Rotation.RotateVector(spin);
    EXPECT_NEAR((rooms.Physics.GetAngularVelocity(rooms.BodyOf(crate)) - turned).Magnitude(), 0.0f, 0.02f);
}

// In a floor facing a floor it rises as high as it fell from, over and over.
TEST(BodyCrossing, FallingThroughTwoFloorsKeepsItsHeight)
{
    for (const float metres : kNear)
    {
        SCOPED_TRACE(metres);
        Crates rooms(FacingNamed("FloorToFloor"), far_places::PlaceOut(metres, 0));
        constexpr float kDrop = 2.0f;
        const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -kDrop), Vec3d::Zero(), 1.0f);
        const auto height = [&] {
            return std::min(std::abs(rooms.Centre(crate).Y - rooms.RoomDoor.Y),
                            std::abs(rooms.Centre(crate).Y - rooms.HallDoor.Y));
        };
        float highest = 0.0f;
        float lowestApex = kDrop;
        for (int pass = 0; pass < 200; ++pass)
        {
            const std::uint64_t crossed = rooms.Crossed();
            float apex = 0.0f;
            for (int tick = 0; tick < 200 && rooms.Crossed() == crossed; ++tick)
            {
                rooms.Step(1);
                apex = std::max(apex, height());
            }
            ASSERT_GT(rooms.Crossed(), crossed) << "pass " << pass;
            highest = std::max(highest, apex);
            lowestApex = std::min(lowestApex, apex);
        }
        EXPECT_LE(highest, kDrop * 1.15f);
        EXPECT_GE(lowestApex, kDrop * 0.85f);
    }
}

TEST(BodyCrossing, ManyPassesThroughAFloorAndACeilingStayOnTheLine)
{
    Crates rooms(FacingNamed("FloorToCeiling"));
    const EntityId crate = rooms.Crate(Vec3d(0.1f, -0.05f, -1.0f), Vec3d::Zero());
    const PhysicsBodyId body = [&] {
        rooms.Step(1);
        return rooms.BodyOf(crate);
    }();
    // The hall's ceiling opens over nothing, so each pass starts again from the room.
    int passes = 0;
    for (; passes < 2000; ++passes)
    {
        rooms.Physics.SetLinearVelocity(body, rooms.Faces.RoomRotation.RotateVector(Vec3d(0.0f, 0.0f, 9.0f)));
        const std::uint64_t crossed = rooms.Crossed();
        for (int tick = 0; tick < 60 && rooms.Crossed() == crossed; ++tick)
            rooms.Step(1);
        ASSERT_EQ(rooms.Crossed(), crossed + 1) << "pass " << passes;
        rooms.Physics.SetLinearVelocity(body, rooms.Door().FrameB.Normal * -9.0f);
        for (int tick = 0; tick < 60 && rooms.Crossed() == crossed + 1; ++tick)
            rooms.Step(1);
        ASSERT_EQ(rooms.Crossed(), crossed + 2) << "back on pass " << passes;
    }
    const Vec2d at = ApertureCoordinates(rooms.Door().FrameA, rooms.Centre(crate));
    const Vec2d began = ApertureCoordinates(rooms.Door().FrameA, rooms.InTheRoom(Vec3d(0.1f, -0.05f, -1.0f)));
    EXPECT_NEAR(at.X, began.X, 0.02f);
    EXPECT_NEAR(at.Y, began.Y, 0.02f);
}

// Two crates in the opening together still meet, and neither meets one in the room behind the wall.
TEST(BodyCrossing, WhatReachesThroughPassesWhatStandsBehindTheWall)
{
    Crates rooms(FacingNamed("WallToWall"));
    const EntityId behind = rooms.Crate(Vec3d(0.0f, 0.0f, 0.75f), Vec3d::Zero());
    const EntityId first = rooms.Crate(Vec3d(0.0f, 0.0f, -0.4f), Vec3d(0.0f, 0.0f, 2.0f), 0.0f,
        Vec3d(0.2f, 0.2f, 0.8f));
    rooms.Step(1);
    // Stopped with its nose a metre through the wall, where the other stands.
    for (int tick = 0; tick < 60 && rooms.InFrontOfTheRoomDoor(first) > 0.05f; ++tick)
        rooms.Step(1);
    EXPECT_LT(Vec3d::Distance(rooms.Centre(behind), rooms.InTheRoom(Vec3d(0.0f, 0.0f, 0.75f))), 1e-3f);

    rooms.Physics.SetLinearVelocity(rooms.BodyOf(first), Vec3d::Zero());
    const EntityId second = rooms.Crate(Vec3d(0.0f, 0.0f, -1.8f), Vec3d(0.0f, 0.0f, 4.0f));
    rooms.Step(40);
    EXPECT_EQ(rooms.Crossings(first), 1u) << "pushed the rest of the way by the second";
    EXPECT_LT(Vec3d::Distance(rooms.Centre(behind), rooms.InTheRoom(Vec3d(0.0f, 0.0f, 0.75f))), 1e-3f);
    EXPECT_LT(rooms.VelocityOf(second).Magnitude(), 3.9f);
}

TEST(BodyCrossing, AFastCrateFindsTheOpeningAndNotTheWall)
{
    for (const float from : { 0.31f, 0.8f, 1.7f, 2.9f })
        for (const float speed : { 30.0f, 80.0f })
        {
            SCOPED_TRACE(std::to_string(from) + " m out at " + std::to_string(speed));
            Crates rooms(FacingNamed("WallToWall"));
            const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -from), Vec3d(0.0f, 0.0f, speed));
            rooms.Step(10);
            EXPECT_EQ(rooms.Crossings(crate), 1u);
            EXPECT_NEAR(rooms.VelocityOf(crate).Magnitude(), speed, 0.01f * speed);
        }
}

// A crate longer than the sets reach asks its link for what it needs.
TEST(BodyCrossing, ALongCrateGoesThrough)
{
    Crates rooms(FacingNamed("WallToWall"));
    const EntityId beam = rooms.Crate(Vec3d(0.0f, 0.0f, -3.0f), Vec3d(0.0f, 0.0f, 4.0f), 0.0f, Vec3d(0.1f, 0.1f, 2.5f));
    rooms.Step(60);
    EXPECT_EQ(rooms.Crossings(beam), 1u);
    EXPECT_NEAR(rooms.VelocityOf(beam).Magnitude(), 4.0f, 0.05f);
}

TEST(BodyCrossing, OneAtRestHalfwayThroughFallsAsleepThere)
{
    for (const float at : { -0.15f, -0.001f, 0.0f })
    {
        SCOPED_TRACE(at);
        Crates rooms(FacingNamed("WallToWall"));
        rooms.AddFloors();
        const EntityId crate = rooms.Crate(Vec3d(0.0f, -0.8f, at), Vec3d::Zero(), 1.0f);
        rooms.Step(240);
        EXPECT_FALSE(rooms.Physics.IsBodyActive(rooms.BodyOf(crate)));
        EXPECT_LE(rooms.Crossed(), 1u);
        EXPECT_NEAR(rooms.Centre(crate).Y, rooms.RoomDoor.Y - 0.8f, 0.01f);
    }
}

TEST(BodyCrossing, AnEndThatLetsNothingInIsAWall)
{
    Crates rooms(FacingNamed("WallToWall"), Vec3d::Zero(), DockDirectionBToA);
    const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.8f), Vec3d(0.0f, 0.0f, 5.0f));
    rooms.Step(60);
    EXPECT_EQ(rooms.Crossed(), 0u);
    EXPECT_GE(rooms.InFrontOfTheRoomDoor(crate), 0.2f - 0.03f);
}

// It stands in the exit's opening until it is clear of it, though that lets nothing in.
TEST(BodyCrossing, ItComesAllTheWayOutOfAnEndThatLetsNothingIn)
{
    Crates rooms(FacingNamed("WallToWall"), Vec3d::Zero(), DockDirectionAToB);
    const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.8f), Vec3d(0.0f, 0.0f, 1.0f));
    rooms.Step(120);
    EXPECT_EQ(rooms.Crossed(), 1u);
    EXPECT_NEAR(rooms.VelocityOf(crate).Magnitude(), 1.0f, 0.02f);
    EXPECT_GT(rooms.InFrontOfTheHallDoor(crate), 0.5f);
    EXPECT_EQ(rooms.AtApertures.PutInFront(), 0u);
}

TEST(BodyCrossing, WhatAJointHoldsMeetsTheWall)
{
    Crates rooms(FacingNamed("WallToWall"));
    const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.8f), Vec3d::Zero());
    rooms.Step(1);
    DistanceConstraintDesc rope;
    rope.A = rooms.BodyOf(crate);
    rope.B = JointEnd::World();
    rope.AnchorInB = rooms.InTheRoom(Vec3d(0.0f, 0.0f, -1.5f));
    rope.MaxDistance = 20.0f;
    ASSERT_TRUE(rooms.Physics.AddDistanceConstraint(rope).IsValid());
    rooms.Physics.SetLinearVelocity(rooms.BodyOf(crate),
        rooms.Faces.RoomRotation.RotateVector(Vec3d(0.0f, 0.0f, 5.0f)));
    rooms.Step(60);
    EXPECT_EQ(rooms.Crossed(), 0u);
    EXPECT_GE(rooms.InFrontOfTheRoomDoor(crate), 0.2f - 0.03f);
}

TEST(BodyCrossing, ALinkThatGoesPutsWhatStoodInItInFrontOfTheWall)
{
    for (const Facing& facing : Facings())
    {
        SCOPED_TRACE(facing.Name);
        Crates rooms(facing);
        const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.4f), Vec3d(0.0f, 0.0f, 1.0f));
        for (int tick = 0; tick < 60 && rooms.Crossed() == 0; ++tick)
            rooms.Step(1);
        ASSERT_EQ(rooms.Crossed(), 1u);
        const ApertureFrame hall = rooms.Door().FrameB;
        ASSERT_LT(ApertureSignedDistance(hall, rooms.Centre(crate)), 0.1f);
        rooms.DestroyLinks();
        rooms.Resolve();
        rooms.Step(1);
        EXPECT_GE(ApertureSignedDistance(hall, rooms.Centre(crate)), 0.2f - 0.03f);
        EXPECT_LT(ApertureSignedDistance(hall, rooms.Centre(crate)), 0.4f);
        rooms.Step(30);
        EXPECT_LT(rooms.VelocityOf(crate).Magnitude(), 1.1f) << "the wall did not throw it";
    }
}

TEST(BodyCrossing, OneHopATickStopsInFrontOfASecondOpening)
{
    for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
    {
        SCOPED_TRACE(gravity == LinkGravity::Carried ? "carried" : "preserved");
        Crates rooms(FacingNamed("WallToFloor"), Vec3d::Zero(), DockDirectionBoth, gravity);
        rooms.AddWindowFacingTheHallDoor(0.3f);
        const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.4f), Vec3d(0.0f, 0.0f, 45.0f), 0.0f,
            Vec3d(0.1f, 0.1f, 0.1f));
        rooms.Step(1);
        EXPECT_EQ(rooms.Crossings(crate), 1u);
        EXPECT_EQ(rooms.Traversal.BodyStats().StoppedAtSecondAperture, 1u);
        EXPECT_LT(rooms.InFrontOfTheHallDoor(crate), 0.3f) << "short of the second";
        rooms.Step(1);
        EXPECT_EQ(rooms.Crossings(crate), 2u);
        EXPECT_NEAR(rooms.VelocityOf(crate).Magnitude(), 45.0f, 0.5f);
    }
}

TEST(BodyCrossing, BetweenTwoOpeningsItTakesTheOneItGoesInto)
{
    Crates rooms(FacingNamed("WallToWall"));
    rooms.AddWindowFacingTheHallDoor(0.6f);
    const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.4f), Vec3d(0.0f, 0.0f, 1.0f));
    rooms.Step(90);
    EXPECT_EQ(rooms.Crossings(crate), 2u);
    EXPECT_NEAR(rooms.VelocityOf(crate).Magnitude(), 1.0f, 0.02f);
}

TEST(BodyCrossing, ACharacterBehindTheWallDoesNotMeetWhatReachesThroughIt)
{
    Crates rooms(FacingNamed("WallToWall"));
    const EntityId beam = rooms.Crate(Vec3d(0.0f, 0.0f, -0.9f), Vec3d(0.0f, 0.0f, 2.0f), 0.0f,
        Vec3d(0.2f, 0.2f, 0.85f));
    while (rooms.Crossed() == 0 && rooms.InFrontOfTheRoomDoor(beam) > 0.04f)
        rooms.Step(1);
    ASSERT_EQ(rooms.Crossed(), 0u);
    rooms.Physics.SetLinearVelocity(rooms.BodyOf(beam), Vec3d::Zero());
    CharacterMover walker(rooms.Physics, CharacterMoverConfig{}, rooms.InTheRoom(Vec3d(-1.0f, 0.0f, 1.1f)));
    CharacterMoveRequest move(Vec3d::Zero(), Vec3d::Up());
    move.DeltaSeconds = kDt;
    move.Velocity = rooms.Faces.RoomRotation.RotateVector(Vec3d(4.0f, 0.0f, 0.0f));
    for (int tick = 0; tick < 30; ++tick)
        (void)walker.Move(move);
    EXPECT_NEAR(Vec3d::Distance(walker.GetPosition(), rooms.InTheRoom(Vec3d(1.0f, 0.0f, 1.1f))), 0.0f, 0.05f);
}

// Which way it falls goes through a link that carries gravity with it, so its whole arc does.
TEST(BodyCrossing, ALinkThatCarriesGravityCarriesTheArcAndBackAgainItIsTheWorlds)
{
    for (const Facing& facing : Facings())
    {
        SCOPED_TRACE(facing.Name);
        Crates open(facing);
        Crates rooms(facing, Vec3d::Zero(), DockDirectionBoth, LinkGravity::Carried);
        const Vec3d start(-0.1f, 0.2f, -0.6f);
        const Vec3d velocity(0.0f, 0.0f, 6.0f);
        // The same throw where there is no wall and no door.
        const Vec3d clear = facing.RoomRotation.RotateVector(Vec3d(0.0f, 0.0f, -100.0f));
        const EntityId flown = open.Crate(start + Vec3d(0.0f, 0.0f, -100.0f), velocity, 1.0f);
        const EntityId crate = rooms.Crate(start, velocity, 1.0f);
        constexpr int kTicks = 20;
        open.Step(kTicks);
        rooms.Step(kTicks);
        ASSERT_EQ(rooms.Crossed(), 1u);
        const Transform3f& through = rooms.Door().AToB;
        EXPECT_LT((rooms.Centre(crate) - through.TransformPoint(open.Centre(flown) - clear)).Magnitude(), 0.01f);
        EXPECT_LT((rooms.VelocityOf(crate) - through.Rotation.RotateVector(open.VelocityOf(flown))).Magnitude(), 0.02f);
        const Vec3d turnedUp = through.Rotation.RotateVector(Vec3d::Up());
        EXPECT_LT((rooms.UpOfBody(crate) - turnedUp).Magnitude(), 5.0e-3f);
        EXPECT_EQ(rooms.Physics.OwnUpCount(), turnedUp.Y > 0.999f ? 0u : 1u);

        rooms.Physics.TeleportBody(rooms.BodyOf(crate), rooms.InTheHall(Vec3d(0.0f, 0.0f, -0.6f)), Quatf::Identity());
        rooms.Physics.SetLinearVelocity(rooms.BodyOf(crate), rooms.Door().FrameB.Normal * -6.0f);
        rooms.Step(kTicks);
        ASSERT_EQ(rooms.Crossed(), 2u);
        EXPECT_TRUE(SameFrameBytes(rooms.FrameOfBody(crate), GravityFrame{}));
        EXPECT_EQ(rooms.UpOfBody(crate), Vec3d::Up());
        EXPECT_EQ(rooms.Physics.OwnUpCount(), 0u);
    }
}

TEST(BodyCrossing, ALinkThatPreservesGravityLeavesWhicheverWayItFell)
{
    const GravityFrame onAWall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    for (const Facing& facing : Facings())
        for (const bool hasItsOwn : { false, true })
        {
            SCOPED_TRACE(std::string(facing.Name) + (hasItsOwn ? ", its own" : ", the World's"));
            Crates rooms(facing);
            const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.6f), Vec3d(0.0f, 0.0f, 6.0f), 1.0f);
            if (hasItsOwn)
                rooms.Runtime.Entities().AddComponent<GravityFrame>(crate, onAWall);
            rooms.Step(20);
            ASSERT_EQ(rooms.Crossed(), 1u);
            EXPECT_EQ(rooms.UpOfBody(crate), hasItsOwn ? UpOf(onAWall) : Vec3d::Up());
            EXPECT_EQ(rooms.Runtime.Entities().HasComponent<GravityFrame>(crate), hasItsOwn);
        }
}

namespace
{
const Quatf kAcrossTheHall[] = { far_places::TurnedDegrees(90, 0), far_places::TurnedDegrees(0, 0, 90),
                                 far_places::TurnedDegrees(0, 0, 180), far_places::TurnedDegrees(-50, -30, 30) };
} // namespace

// The two floors are one to it, so neither side pulls it over to the other.
TEST(BodyCrossing, AcrossAPlaneThatTurnsGravityItLiesStillAndSleeps)
{
    for (const Quatf& hall : kAcrossTheHall)
        for (const float at : { -0.15f, -0.001f, 0.0f, 0.001f })
        {
            SCOPED_TRACE(std::to_string(hall.W) + " at " + std::to_string(at));
            Crates rooms({ "TurnedHall", Quatf::Identity(), hall }, Vec3d::Zero(), DockDirectionBoth,
                         LinkGravity::Carried);
            rooms.AddFloors();
            const EntityId crate = rooms.Crate(Vec3d(0.0f, -0.78f, at), Vec3d::Zero(), 1.0f);
            rooms.Step(300);
            EXPECT_FALSE(rooms.Physics.IsBodyActive(rooms.BodyOf(crate)));
            EXPECT_LE(rooms.Crossed(), 1u);
            const Vec3d centre = rooms.Centre(crate);
            const float height = rooms.Crossed() == 0 ? centre.Y : rooms.SeenFromTheHallDoor(centre).Y;
            EXPECT_NEAR(height, -0.8f, 0.01f);
        }
}

// Held right at the plane, still or by something that shakes: it may pass to and fro, and falls the same way seen from
// the room.
TEST(BodyCrossing, HeldAtAPlaneThatTurnsGravityItHangsWhereItIsHeld)
{
    for (const Quatf& hall : kAcrossTheHall)
        for (const float shake : { 0.0f, 0.001f })
        {
            SCOPED_TRACE(std::to_string(hall.W) + " shaken by " + std::to_string(shake));
            Crates rooms({ "TurnedHall", Quatf::Identity(), hall }, Vec3d::Zero(), DockDirectionBoth,
                         LinkGravity::Carried);
            const EntityId crate = rooms.Crate(Vec3d(0.0f, 0.0f, -0.01f), Vec3d::Zero(), 1.0f);
            rooms.Step(1);
            DrivenPoseConstraintDesc hold;
            hold.Follower = rooms.BodyOf(crate);
            hold.TargetFollowsThroughLinks = true;
            hold.LinearDrive = { PoseDriveResponse::Spring, 6.0f, 1.0f, 1000.0f };
            hold.AngularDrive = { PoseDriveResponse::Spring, 6.0f, 1.0f, 1000.0f };
            const PhysicsConstraintId held = rooms.Physics.AddDrivenPoseConstraint(hold);
            ASSERT_TRUE(held.IsValid());
            float lowest = 0.0f;
            float highest = -1.0f;
            for (int tick = 0; tick < 300; ++tick)
            {
                const bool isThrough = rooms.Crossings(crate) % 2 == 1;
                const Transform3f toBody = isThrough ? rooms.Door().AToB : Transform3f::Identity();
                const Vec3d target(0.0f, 0.0f, tick % 2 == 0 ? shake : -shake);
                rooms.Physics.SetDrivenPoseTarget(
                    held, { .WorldFrame = { toBody.TransformPoint(rooms.InTheRoom(target)), toBody.Rotation } });
                rooms.Step(1);
                const bool isThroughNow = rooms.Crossings(crate) % 2 == 1;
                const Vec3d seen = isThroughNow ? rooms.Door().BToA.TransformPoint(rooms.Centre(crate)) : rooms.Centre(crate);
                if (tick < 120)
                    continue;
                lowest = std::min(lowest, seen.Y);
                highest = std::max(highest, seen.Y);
                const Vec3d up = UpOf(rooms.FrameOfBody(crate));
                ASSERT_GT((isThroughNow ? rooms.Door().BToA.Rotation.RotateVector(up) : up).Y, 0.9999f) << tick;
            }
            std::cout << "[ measured ] crossed " << rooms.Crossed() << " times in 300 ticks, hangs from " << lowest
                      << " to " << highest << " m\n";
            EXPECT_LT(highest - lowest, 0.002f);
        }
}

// What sticks out of the far end is a floor to what falls that way there.
TEST(BodyCrossing, WhatStandsOnOneThatLiesAcrossAPlaneThatTurnsGravityStandsStill)
{
    for (const Quatf& hall : kAcrossTheHall)
    {
        SCOPED_TRACE(hall.W);
        Crates rooms({ "TurnedHall", Quatf::Identity(), hall }, Vec3d::Zero(), DockDirectionBoth, LinkGravity::Carried);
        rooms.AddFloors();
        const EntityId beam = rooms.Crate(Vec3d(0.0f, -0.8f, -0.1f), Vec3d::Zero(), 1.0f, Vec3d(0.2f, 0.2f, 0.6f));
        RigidBody body{ .Motion = BodyMotion::Dynamic, .Mass = 5.0f };
        const EntityId onIt = rooms.Body(CollisionShape::MakeBox(kCrateHalf),
                                         { rooms.InTheHall(Vec3d(0.0f, -0.38f, -0.3f)), hall, Vec3d::One() }, body, kHall);
        rooms.Runtime.Entities().AddComponent<GravityFrame>(onIt, GravityFrameTurnedBy(rooms.Door().AToB.Rotation));
        rooms.Step(300);
        EXPECT_EQ(rooms.Crossed(), 0u);
        EXPECT_FALSE(rooms.Physics.IsBodyActive(rooms.BodyOf(beam)));
        EXPECT_FALSE(rooms.Physics.IsBodyActive(rooms.BodyOf(onIt)));
        const Vec3d stands = rooms.SeenFromTheHallDoor(rooms.Centre(onIt));
        EXPECT_LT((stands - Vec3d(0.0f, -0.4f, -0.3f)).Magnitude(), 0.03f);
        EXPECT_EQ(rooms.Physics.LinkContactCount(), 1u);
    }
}
