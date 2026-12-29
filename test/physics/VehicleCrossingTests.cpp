// Vehicles through a link, with whoever sits in them (docs/zone/links.md, "Bodies";
// docs/gameplay/seats.md, "Through a link").

#include "LinkCrossingHost.h"
#include "LinkedScene.h"
#include "SeatScene.h"

#include <app/LinkTraversalSystem.h>
#include <math/geometry/3d/RigidMapping.h>
#include <physics/BodiesAtApertures.h>
#include <seat/SeatsThroughLinks.h>
#include <world/GravityFrame.h>
#include <zone/CrossesZones.h>
#include <zone/CrossingPoints.h>
#include <zone/ResolvedLinks.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <vector>

namespace
{
using namespace LinkCrossingTest;

constexpr float kHalfOpening = 1.5f;
constexpr Vec3d kEntry(0.0f, kHalfOpening, -10.0f);
constexpr Vec3d kExit(100.0f, kHalfOpening, 0.0f);
// Well ahead of the middle of the car, and well behind it.
constexpr Vec3d kAhead(-0.4f, 0.5f, -1.2f);
constexpr Vec3d kBehind(0.4f, 0.5f, 1.2f);

// A doorway in a wall ahead of the car that leads out of another wall, which faces elsewhere.
struct LinkedRoad : LinkedScene<SeatScene>
{
    explicit LinkedRoad(const Quatf& exitFacing = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)),
                        const Vec3d& exit = kExit, std::uint32_t directions = DockDirectionBoth,
                        LinkGravity gravity = LinkGravity::Preserved)
    {
        const Quatf entryFacing = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
        Link = Doorway(kDoor, { kRoom, kRoomAperture, kEntry, entryFacing }, { kHall, kHallAperture, exit, exitFacing },
                       kHalfOpening, directions, gravity);
        EXPECT_EQ(Runtime.FindZone(kRoom)->Partition, kHere);
    }

    // A car at rest facing the doorway, with someone ahead of its middle at the wheel and someone behind it.
    void ParkBeforeTheDoor(float back = 4.0f, bool passengerMayLeave = true)
    {
        Car = Drivable(kCar, At(Vec3d(0.0f, kRide, kEntry.Z + 2.0f + back)));
        Driving = SeatIn(Car, kAhead, true);
        Beside = SeatIn(Car, kBehind, false);
        Tick(60);
        Driver = Player(Vec3d(-3.0f, 0.0f, 0.0f));
        Passenger = Character(Vec3d(3.0f, 0.0f, 0.0f));
        Entities().AddComponent<CrossesZones>(Driver);
        if (passengerMayLeave)
            Entities().AddComponent<CrossesZones>(Passenger);
        Tick(2);
        Board(Driver, Driving);
        Board(Passenger, Beside);
    }

    Vec3d MiddleOfTheCar() { return Simulation().GetMassProperties(BodyOf(Car)).CenterOfMass; }

    bool HasBackedAway() { return MiddleOfTheCar().X < 0.5f * kExit.X && MiddleOfTheCar().Z > kEntry.Z + 5.0f; }

    // While the middle of the car is still on this side.
    bool IsPastTheDoor(EntityId occupant)
    {
        return VehicleSpaceToOccupant(Reader(), occupant) != Transform3f::Identity();
    }
    Transform3f CarPose() { return SeatScene::At(PoseOf(Car).Position, PoseOf(Car).Rotation); }

    void ExpectItDroveUpToTheWall()
    {
        EXPECT_EQ(Crossed(), 0u);
        EXPECT_GT(MiddleOfTheCar().Z, kEntry.Z + 1.8f);
        EXPECT_LT(MiddleOfTheCar().Z, kEntry.Z + 2.6f);
    }

    // Whoever sits is where their seat really is, and that is never behind a door.
    void ExpectBothSeated()
    {
        const auto expectSeated = [&](EntityId occupant, EntityId seat) {
            ASSERT_TRUE(Verbs.Seated(occupant));
            const Transform3f raw = ComposeWorldTransform(Reader(), seat);
            const Transform3f real = VehicleSpaceToOccupant(Reader(), occupant) * raw;
            EXPECT_NEAR((Middle(occupant) - real.Position).Magnitude(), 0.0f, 1e-3f);
            for (const ApertureFrame* door : { &Door().FrameA, &Door().FrameB })
            {
                const float ahead = ApertureSignedDistance(*door, Middle(occupant));
                const bool isBehind = ahead < 0.0f && ahead > -5.0f
                    && InsideApertureRectangle(*door, ApertureCoordinates(*door, Middle(occupant)), 0.0f);
                EXPECT_FALSE(isBehind) << ahead;
            }
        };
        expectSeated(Driver, Driving);
        expectSeated(Passenger, Beside);
    }
    // Until `done`, or the ticks are used up.
    template <typename Done>
    bool TickUntil(const Done& done, int ticks = 600)
    {
        for (int tick = 0; tick < ticks && !::testing::Test::HasFailure(); ++tick)
        {
            if (done())
                return true;
            Tick();
            ExpectBothSeated();
        }
        return done();
    }

    WorldLink Link{};
    std::function<void()> AfterBodies; // once the step is done, before anything goes through a link
    EntityId Driver;
    EntityId Passenger;

protected:
    void AfterStep(PhysicsContext& context) override
    {
        Mover.Physics(context);
        if (AfterBodies)
            AfterBodies();
        Traversal->Physics(context);
        Seats.Physics(context);
        PropagateTransforms(Entities(), context.Partitions, TransformPropagationDomain::Simulation);
        FixedLogicContext logic{ .Config = context.Config, .Runtime = context.Runtime, .Time = context.Time,
                                 .Entities = context.Entities, .Partitions = context.Partitions };
        Traversal->FixedLogic(logic);
    }
};
} // namespace

// As the same drive on open ground goes, seen through the link. All in one gear: rounding can move a shift by a tick
// or two, and the two drives are then no longer the same.
TEST(VehicleCrossing, ACarDrivesThroughAsIfTheRoadWentOn)
{
    constexpr float kThrottle = 0.5f;
    LinkedRoad road;
    road.ParkBeforeTheDoor(2.0f);
    SeatScene open;
    open.Car = open.Drivable(SeatScene::kCar, SeatScene::At(Vec3d(0.0f, SeatScene::kRide, kEntry.Z + 4.0f)));
    open.Tick(66);
    for (int tick = 0; tick < 135; ++tick)
    {
        road.Stick = Vec2d(0.0f, kThrottle);
        road.Tick();
        road.ExpectBothSeated();
        open.Steer(open.Car, { .Throttle = kThrottle });
        open.Tick();
    }
    EXPECT_EQ(road.Crossed(), 1u);
    ASSERT_EQ(road.Vehicles().Read(road.Car)->Gear, 1);
    ASSERT_EQ(open.Vehicles().Read(open.Car)->Gear, 1);
    EXPECT_LT(open.PoseOf(open.Car).Position.Z, kEntry.Z - 2.5f) << "all of it is through";
    const BodyTransform drove = open.PoseOf(open.Car);
    const Transform3f expected = road.Door().AToB * SeatScene::At(drove.Position, drove.Rotation);
    const Transform3f got = road.CarPose();
    EXPECT_NEAR((got.Position - expected.Position).Magnitude(), 0.0f, 0.05f);
    EXPECT_NEAR(std::abs(got.Rotation.Dot(expected.Rotation)), 1.0f, 1e-3f);
    const Vec3d speed = open.Simulation().GetLinearVelocity(open.BodyOf(open.Car));
    EXPECT_NEAR((road.Simulation().GetLinearVelocity(road.BodyOf(road.Car))
                 - road.Door().AToB.Rotation.RotateVector(speed)).Magnitude(), 0.0f, 0.05f);
}

// What a car is drawn by while it is partway through (docs/renderer/straddling-meshes.md, "The table").
TEST(VehicleCrossing, TheMiddleOfTheCarIsThePointItIsSaidToCrossBy)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor(2.0f);
    road.Stick = Vec2d(0.0f, 0.5f);
    int looked = 0;
    for (int tick = 0; tick < 135; ++tick)
    {
        road.Tick();
        const CrossingPoints* points = road.Reader().TryGetResource<CrossingPoints>();
        const Vec3d* local = points != nullptr ? points->Find(road.Car) : nullptr;
        if (local == nullptr)
            continue;
        ++looked;
        ASSERT_NEAR((road.CarPose().TransformPoint(*local) - road.MiddleOfTheCar()).Magnitude(), 0.0f, 1e-3f) << tick;
    }
    EXPECT_EQ(road.Crossed(), 1u);
    EXPECT_GT(looked, 60) << "on both sides of the door";
}

TEST(VehicleCrossing, EachCrossesWhenTheirOwnSeatDoes)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    const float yaw = road.YawOf(road.Driver);
    road.Stick = Vec2d(0.0f, 0.4f);
    const std::uint32_t atRest = road.Relocated(road.Driver);
    ASSERT_TRUE(road.TickUntil([&] { return road.Relocated(road.Driver) > atRest; }));
    EXPECT_EQ(road.Crossed(), 0u) << "the driver sits ahead of the middle of the car";
    ASSERT_TRUE(road.TickUntil([&] { return road.Crossed() == 1; }));
    const std::uint32_t sat = road.Relocated(road.Passenger);
    ASSERT_TRUE(road.TickUntil([&] { return road.Relocated(road.Passenger) > sat; }));
    road.TickUntil([] { return false; }, 60);

    const float turned = YawOfRotation(road.Door().AToB.Rotation);
    EXPECT_NEAR(std::remainder(road.YawOf(road.Driver) - yaw - turned, 2.0f * std::numbers::pi_v<float>), 0.0f, 0.02f);
    EXPECT_NEAR((road.VelocityOf(road.Driver) - road.Simulation().GetLinearVelocity(road.BodyOf(road.Car))).Magnitude(),
                0.0f, 0.5f);
    const StoragePartitionId hall = road.Runtime.FindZone(kHall)->Partition;
    for (const EntityId moved : { road.Car, road.Driver, road.Passenger })
        EXPECT_EQ(road.Reader().GetEntityPartition(moved), hall);
    EXPECT_TRUE(road.Reader().GetResource<SeatsThroughLinks>().All.empty());
}

TEST(VehicleCrossing, ACarThatBacksOutBringsEveryoneBack)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    road.Stick = Vec2d(0.0f, 0.4f);
    ASSERT_TRUE(road.TickUntil([&] { return road.IsPastTheDoor(road.Driver); }));
    road.Stick = Vec2d(0.0f, -0.6f);
    ASSERT_TRUE(road.TickUntil([&] { return road.HasBackedAway(); }, 900));
    EXPECT_EQ(road.Crossed() % 2, 0u);
    const StoragePartitionId room = road.Runtime.FindZone(kRoom)->Partition;
    for (const EntityId back : { road.Car, road.Driver, road.Passenger })
        EXPECT_EQ(road.Reader().GetEntityPartition(back), room);
    EXPECT_NEAR(road.YawOf(road.Driver), 0.0f, 0.05f);
}

TEST(VehicleCrossing, ACarBacksOutOfAOneWayLinkWithItsDriver)
{
    LinkedRoad road(Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)), kExit, DockDirectionAToB);
    road.ParkBeforeTheDoor();
    road.Stick = Vec2d(0.0f, 0.4f);
    ASSERT_TRUE(road.TickUntil([&] { return road.IsPastTheDoor(road.Driver); }));
    road.Entities().TryGet<RigidBody>(road.Car)->LinearVelocity = Vec3d::Zero();
    road.Simulation().SetLinearVelocity(road.BodyOf(road.Car), Vec3d(0.0f, 0.0f, 1.0f));
    road.Stick = Vec2d(0.0f, -0.6f);
    ASSERT_TRUE(road.TickUntil([&] { return road.HasBackedAway(); }, 900));
    EXPECT_EQ(road.Crossed(), 0u);
}

// Out of a slope high in the air: the car comes out tilted, and who sits in it upright.
TEST(VehicleCrossing, AnExitThatTiltsTheCarTurnsItWholeAndLeavesThemUpright)
{
    LinkedRoad road(Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-60.0f)), Vec3d(100.0f, 12.0f, 0.0f));
    road.ParkBeforeTheDoor();
    road.Stick = Vec2d(0.0f, 1.0f);
    ASSERT_TRUE(road.TickUntil([&] { return road.Crossed() == 1; }));
    const Vec3d up = road.PoseOf(road.Car).Rotation.RotateVector(Vec3d::Up());
    EXPECT_NEAR(up.Dot(road.Door().AToB.Rotation.RotateVector(Vec3d::Up())), 1.0f, 0.02f);
    road.TickUntil([] { return false; }, 10);
    const Vec3d stands = road.Reader().TryGet<LocalTransform>(road.Driver)->Value.Rotation.RotateVector(Vec3d::Up());
    EXPECT_NEAR(stands.Y, 1.0f, 1e-3f);
}

// A seat holds whoever sits in it by the World's up, whichever way the car falls.
TEST(VehicleCrossing, ThroughALinkThatCarriesGravityTheCarsTurnsAndWhoSitsInItKeepTheirOwn)
{
    LinkedRoad road(Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-60.0f)), Vec3d(100.0f, 12.0f, 0.0f),
                    DockDirectionBoth, LinkGravity::Carried);
    road.ParkBeforeTheDoor();
    const GravityFrame before = GravityFrameOf(road.Reader(), road.Driver);
    road.Stick = Vec2d(0.0f, 1.0f);
    const std::uint32_t atRest = road.Relocated(road.Driver);
    ASSERT_TRUE(road.TickUntil([&] { return road.Relocated(road.Driver) > atRest; }));
    EXPECT_FALSE(KeepsWorldUp(road.Door().AToB.Rotation));
    EXPECT_TRUE(SameFrameBytes(GravityFrameOf(road.Reader(), road.Driver), before));
    ASSERT_TRUE(road.TickUntil([&] { return road.Crossed() == 1; }));
    road.TickUntil([] { return false; }, 10);
    const Vec3d carried = road.Door().AToB.Rotation.RotateVector(Vec3d::Up());
    EXPECT_LT((road.Simulation().GetUp(road.BodyOf(road.Car)) - carried).Magnitude(), 5.0e-3f);
    EXPECT_TRUE(SameFrameBytes(GravityFrameOf(road.Reader(), road.Driver), before));
    const Vec3d stands = road.Reader().TryGet<LocalTransform>(road.Driver)->Value.Rotation.RotateVector(Vec3d::Up());
    EXPECT_NEAR(stands.Y, 1.0f, 1e-3f);
}

TEST(VehicleCrossing, GettingOutHalfwayThroughPutsEachOnTheirOwnSide)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    road.Stick = Vec2d(0.0f, 0.3f);
    ASSERT_TRUE(road.TickUntil([&] { return road.IsPastTheDoor(road.Driver)
                                             && road.MiddleOfTheCar().Z < kEntry.Z + 0.6f; }));
    ASSERT_EQ(road.Crossed(), 0u);
    road.Stick = Vec2d::Zero();
    ASSERT_TRUE(road.Leave(road.Driver).Accepted());
    ASSERT_TRUE(road.Leave(road.Passenger).Accepted());
    EXPECT_GT(ApertureSignedDistance(road.Door().FrameB, road.Middle(road.Driver)), 0.0f);
    EXPECT_LT((road.Middle(road.Driver) - kExit).Magnitude(), 5.0f);
    EXPECT_GT(ApertureSignedDistance(road.Door().FrameA, road.Middle(road.Passenger)), 0.0f);
    EXPECT_LT((road.Middle(road.Passenger) - kEntry).Magnitude(), 5.0f);
    road.Tick(30);
    EXPECT_TRUE(road.IsOnFoot(road.Driver));
    EXPECT_TRUE(road.IsOnFoot(road.Passenger));
}

TEST(VehicleCrossing, ALinkThatGoesPartsWhoIsPastIt)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    road.Stick = Vec2d(0.0f, 0.4f);
    ASSERT_TRUE(road.TickUntil([&] { return road.IsPastTheDoor(road.Driver); }));
    ASSERT_EQ(road.Crossed(), 0u);
    const Vec3d at = road.Middle(road.Driver);
    road.CloseTheLink();
    road.Tick(2);
    EXPECT_TRUE(road.IsOnFoot(road.Driver));
    EXPECT_LT((road.Middle(road.Driver) - at).Magnitude(), 1.0f);
    road.Tick(30);
    EXPECT_LT(road.Middle(road.Driver).X, kExit.X - 0.25f) << "out in front of the wall that closed";
    EXPECT_TRUE(road.Verbs.Seated(road.Passenger));
    EXPECT_LT((road.Middle(road.Passenger) - road.PoseOf(road.Car).Position).Magnitude(), 2.0f);
}

TEST(VehicleCrossing, AnEndThatLetsNothingInIsAWallToACar)
{
    LinkedRoad road(Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)), kExit, DockDirectionBToA);
    road.ParkBeforeTheDoor(2.0f);
    road.Stick = Vec2d(0.0f, 0.5f);
    road.TickUntil([] { return false; }, 240);
    road.ExpectItDroveUpToTheWall();
}

TEST(VehicleCrossing, WhatRefusesOneWhoSitsInItIsAWallToTheCar)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor(2.0f, false);
    road.Stick = Vec2d(0.0f, 0.5f);
    road.TickUntil([] { return false; }, 240);
    road.ExpectItDroveUpToTheWall();
    ASSERT_TRUE(road.Leave(road.Passenger).Accepted());
    ASSERT_TRUE(road.Entities().IsAlive(road.Driver));
    for (int tick = 0; tick < 300 && road.Crossed() == 0; ++tick)
        road.Tick();
    EXPECT_EQ(road.Crossed(), 1u);
}

// Nobody is put out of their seat by a zone that does not run yet.
TEST(VehicleCrossing, AZoneThatRunsNothingIsAWallUntilItDoes)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    road.SetParticipation(kHall, { .Visible = true, .Physics = true, .Logic = false, .Audio = true });
    road.Stick = Vec2d(0.0f, 0.5f);
    road.TickUntil([] { return false; }, 240);
    road.ExpectItDroveUpToTheWall();
    road.SetParticipation(kHall, kPlayed);
    EXPECT_TRUE(road.TickUntil([&] { return road.Crossed() == 1; }));
}

TEST(VehicleCrossing, OneTeleportedInTheTickTheyCrossIsOnFootThere)
{
    int ticks = 0;
    {
        LinkedRoad road;
        road.ParkBeforeTheDoor();
        road.Stick = Vec2d(0.0f, 0.4f);
        ASSERT_TRUE(road.TickUntil([&] { ++ticks; return road.IsPastTheDoor(road.Driver); }));
    }
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    road.Stick = Vec2d(0.0f, 0.4f);
    road.Tick(ticks - 2);
    ASSERT_FALSE(road.IsPastTheDoor(road.Driver));
    const Transform3f far(Vec3d(50.0f, 0.0f, 40.0f), Quatf::Identity(), Vec3d::One());
    const Vec3d away = far.TransformPoint(road.Middle(road.Driver));
    road.AfterBodies = [&] {
        (void)RelocateEntity(road.Entities(), road.Driver, RigidRelocation{ .Mapping = far });
    };
    road.Tick();
    road.AfterBodies = {};
    EXPECT_FALSE(road.Verbs.Seated(road.Driver));
    EXPECT_LT((road.Middle(road.Driver) - away).Magnitude(), 0.5f);
    road.Tick();
    EXPECT_TRUE(road.IsOnFoot(road.Driver));
    EXPECT_TRUE(road.Verbs.Seated(road.Passenger));
}

namespace
{
// Ticks from the start of a drive until the middle of the car has gone through.
int TicksToCross()
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    EXPECT_TRUE(road.Leave(road.Passenger).Accepted());
    road.Stick = Vec2d(0.0f, 0.4f);
    int ticks = 0;
    for (; ticks < 600 && road.Crossed() == 0; ++ticks)
        road.Tick();
    return ticks;
}
} // namespace

TEST(VehicleCrossing, OneWhoSitsDownBehindInTheTickTheCarGoesThroughIsOnTheNearSide)
{
    const int crosses = TicksToCross();
    ASSERT_LT(crosses, 600);
    for (const int early : { 0, 1, 2 })
    {
        SCOPED_TRACE(early);
        LinkedRoad road;
        road.ParkBeforeTheDoor();
        ASSERT_TRUE(road.Leave(road.Passenger).Accepted());
        road.Stick = Vec2d(0.0f, 0.4f);
        road.Tick(crosses - 1 - early);
        ASSERT_EQ(road.Crossed(), 0u);
        const float facing = road.YawOf(road.Passenger);
        ASSERT_TRUE(road.Enter(road.Passenger, road.Beside).Accepted());
        road.Tick(1 + early);
        ASSERT_EQ(road.Crossed(), 1u);
        road.ExpectBothSeated();
        EXPECT_LT((road.Middle(road.Passenger) - kEntry).Magnitude(), 5.0f) << "still before the door";
        EXPECT_EQ(road.Reader().GetEntityPartition(road.Passenger), LinkedRoad::kHere);
        EXPECT_NEAR(std::remainder(road.YawOf(road.Passenger) - facing, 2.0f * std::numbers::pi_v<float>), 0.0f, 0.2f);
        road.TickUntil([] { return false; }, 60);
    }
}

TEST(VehicleCrossing, ACarTeleportedInTheTickItGoesThroughLeavesThemBehind)
{
    const int crosses = TicksToCross();
    ASSERT_LT(crosses, 600);
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    ASSERT_TRUE(road.Leave(road.Passenger).Accepted());
    road.Stick = Vec2d(0.0f, 0.4f);
    road.Tick(crosses - 1);
    ASSERT_EQ(road.Crossed(), 0u);
    const Transform3f far(Vec3d(50.0f, 0.0f, 40.0f), Quatf::Identity(), Vec3d::One());
    const Vec3d before = road.Middle(road.Driver);
    road.AfterBodies = [&] { (void)RelocateEntity(road.Entities(), road.Car, RigidRelocation{ .Mapping = far }); };
    road.Tick();
    road.AfterBodies = {};
    ASSERT_EQ(road.Crossed(), 1u);
    road.Tick();
    EXPECT_TRUE(road.IsOnFoot(road.Driver));
    EXPECT_LT((road.Middle(road.Driver) - before).Magnitude(), 1.0f) << "where it sat";
}

// The wheels hang into the opening before anything solid does, over what only stands behind the wall.
TEST(VehicleCrossing, NoWheelStandsOnWhatMovesBehindTheWall)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    const EntityId behind =
        road.Solid(SeatScene::At(Vec3d(0.0f, 0.1f, kEntry.Z - 2.5f)), Vec3d(3.0f, 0.1f, 1.9f), BodyMotion::Kinematic);
    road.Stick = Vec2d(0.0f, 0.5f);
    ASSERT_TRUE(road.TickUntil([&] {
        const std::optional<VehicleReading> reading = road.Vehicles().Read(road.Car);
        for (std::size_t wheel = 0; wheel < reading->WheelCount; ++wheel)
            EXPECT_NE(reading->Wheels[wheel].GroundEntity, behind);
        return road.Crossed() == 1;
    }));
    EXPECT_NEAR(road.PoseOf(road.Car).Position.Y, SeatScene::kRide, 0.05f);
}

TEST(VehicleCrossing, ACarThatTowsMeetsTheWall)
{
    LinkedRoad road;
    road.ParkBeforeTheDoor();
    const EntityId trailer = road.Crate(Vec3d(0.0f, 0.6f, kEntry.Z + 10.0f));
    PhysicsJoint bar;
    bar.Kind = JointKind::Ball;
    bar.A = road.Ref(road.Car);
    bar.B = road.Ref(trailer);
    (void)road.Join(bar, SeatScene::At(Vec3d(0.0f, 0.6f, kEntry.Z + 9.0f)));
    road.Stick = Vec2d(0.0f, 0.5f);
    road.TickUntil([] { return false; }, 300);
    road.ExpectItDroveUpToTheWall();
}
