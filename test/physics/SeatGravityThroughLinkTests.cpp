// Whoever sits in a car that goes through a link comes out under the same gravity as the car, whichever of them goes
// first (docs/gameplay/seats.md, "Whose gravity").

#include "../support/TurnedUps.h"
#include "LinkedRoadScene.h"

#include <controller/Aim.h>
#include <math/geometry/3d/RigidMapping.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <world/GravityFrame.h>
#include <zone/CrossingAdmission.h>
#include <zone/ResolvedLinks.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace
{
using namespace LinkedRoadScene;

// Far from the World's own floor, which would be in the way of a road up a wall.
constexpr Vec3d kFarOff(100.0f, 300.0f, 0.0f);

struct RoadThrough
{
    std::string Name;
    Quatf LinkTurn; // what the link does to the World
    LinkGravity Gravity = LinkGravity::Preserved;
    std::uint32_t Directions = DockDirectionBoth;
};

// The same doorway, with the road going on past it.
struct RoadOnward : LinkedRoad
{
    explicit RoadOnward(const RoadThrough& way)
        : LinkedRoad(way.LinkTurn, kFarOff, way.Directions, way.Gravity)
    {
        const EntityId road =
            Solid(Door().AToB * SeatScene::At(Vec3d(0.0f, -0.5f, kEntry.Z)), Vec3d(40.0f, 0.5f, 40.0f), std::nullopt);
        Entities().TryGet<Collider>(road)->Friction = 1.0f;
    }

    bool IsAcross(EntityId entity) { return (PlaceOf(entity) - kFarOff).Magnitude() < 60.0f; }
    Vec3d PlaceOf(EntityId entity) { return Reader().TryGet<LocalTransform>(entity)->Value.Position; }
    Vec3d UpAcross() { return UpOf(GravityFramePast(Door(), DockSide::A, GravityFrame{})); }
    std::array<EntityId, 2> Occupants() { return { Driver, Passenger }; }

    // The way they look as it is drawn, in the car's own axes: straight ahead is forward.
    Vec3d LooksInTheCar(EntityId occupant)
    {
        const Quatf toCar = (VehicleSpaceToOccupant(Reader(), occupant) * CarPose()).Rotation.Conjugate();
        const Quatf lean = ShortestTurnFromUp(toCar.RotateVector(UpOf(Reader(), occupant)));
        return lean.Conjugate().RotateVector(toCar.RotateVector(AimOf(Reader(), occupant).Direction));
    }
    void ExpectTheirGravityIsTheCars()
    {
        for (const EntityId occupant : Occupants())
        {
            const Vec3d up = UpOf(Reader(), occupant);
            EXPECT_LT((up - (IsAcross(occupant) ? UpAcross() : Vec3d::Up())).Magnitude(), 1.0e-5f);
            EXPECT_LT((up - UpOf(VehicleGravityToOccupant(Reader(), occupant).value())).Magnitude(), 1.0e-5f);
            const Quatf stands = Reader().TryGet<LocalTransform>(occupant)->Value.Rotation;
            EXPECT_LT((stands.RotateVector(Vec3d::Up()) - up).Magnitude(), 1.0e-3f);
            EXPECT_LT((LooksInTheCar(occupant) - Vec3d::Forward()).Magnitude(), 0.05f);
        }
        EXPECT_EQ(UpOf(Reader(), Car), IsAcross(Car) ? UpAcross() : Vec3d::Up());
    }
    // With the look of both checked in every tick.
    template <typename Done>
    bool DriveUntil(float throttle, const Done& done, int ticks = 1500)
    {
        Stick = Vec2d(0.0f, throttle);
        return TickUntil(
            [&] {
                ExpectTheirGravityIsTheCars();
                return done();
            },
            ticks);
    }
    // The driver through and the middle of the car not yet, at rest.
    void StopPartway()
    {
        ASSERT_TRUE(DriveUntil(0.25f, [&] {
            return IsPastTheDoor(Driver) && ApertureSignedDistance(Door().FrameA, MiddleOfTheCar()) < 1.1f;
        }));
        Stick = Vec2d::Zero();
        Handbrake = true;
        ASSERT_FALSE(IsAcross(Car));
        ASSERT_TRUE(IsAcross(Driver));
        ASSERT_FALSE(IsAcross(Passenger));
        Tick(60);
        ASSERT_FALSE(IsAcross(Car));
    }
    bool Stands(EntityId character)
    {
        return IsOnFoot(character) && Reader().TryGet<SupportState>(character)->Kind == SupportKind::Stable;
    }
};

const Quatf kOntoTheWall = TurnedByDegrees(0.0f, 0.0f, 90.0f);

std::vector<RoadThrough> RoadsThrough()
{
    const Quatf aside = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f));
    return { { "carried onto a wall", kOntoTheWall, LinkGravity::Carried },
             { "carried onto the wall ahead", TurnedByDegrees(90.0f, 0.0f, 0.0f), LinkGravity::Carried },
             { "carried onto the ceiling", TurnedByDegrees(180.0f, 0.0f, 0.0f), LinkGravity::Carried },
             { "carried onto no axis at all", TurnedByDegrees(37.0f, 71.0f, -112.0f), LinkGravity::Carried },
             { "carried and turned about up", aside, LinkGravity::Carried },
             { "preserved from floor to floor", aside, LinkGravity::Preserved } };
}
} // namespace

TEST(SeatGravityThroughLink, EachTakesTheLinksGravityAsTheirOwnSeatPassesThereAndBack)
{
    for (const RoadThrough& way : RoadsThrough())
    {
        SCOPED_TRACE(way.Name);
        RoadOnward road(way);
        road.ParkBeforeTheDoor(1.0f);
        const GravityFrame before = GravityFrameOf(road.Reader(), road.Driver);
        int partway = 0;
        const auto isWell = [&](bool across) {
            const bool allAre = road.IsAcross(road.Car) == across && road.IsAcross(road.Driver) == across
                && road.IsAcross(road.Passenger) == across;
            partway += road.IsPastTheDoor(road.Driver) || road.IsPastTheDoor(road.Passenger) ? 1 : 0;
            const ApertureFrame& door = across ? road.Door().FrameB : road.Door().FrameA;
            return allAre && ApertureSignedDistance(door, road.MiddleOfTheCar()) > 3.0f;
        };
        ASSERT_TRUE(road.DriveUntil(0.2f, [&] { return isWell(true); }));
        EXPECT_GT(partway, 30) << "slowly";
        ASSERT_TRUE(road.DriveUntil(-0.4f, [&] { return isWell(false); }));
        EXPECT_EQ(road.Crossed(), 2u);
        for (const EntityId occupant : road.Occupants())
        {
            EXPECT_TRUE(SameFrameBytes(GravityFrameOf(road.Reader(), occupant), before));
        }
    }
}

TEST(SeatGravityThroughLink, ACarThatOnlyPutItsNoseThroughAOneWayLinkBringsItsDriverBack)
{
    RoadOnward road({ "", kOntoTheWall, LinkGravity::Carried, DockDirectionAToB });
    road.ParkBeforeTheDoor(1.0f);
    ASSERT_TRUE(road.DriveUntil(0.2f, [&] { return road.IsPastTheDoor(road.Driver); }));
    ASSERT_NE(UpOf(road.Reader(), road.Driver), Vec3d::Up());
    ASSERT_TRUE(road.DriveUntil(-0.4f, [&] {
        return ApertureSignedDistance(road.Door().FrameA, road.MiddleOfTheCar()) > 3.0f;
    }));
    EXPECT_EQ(road.Crossed(), 0u);
    EXPECT_EQ(UpOf(road.Reader(), road.Driver), Vec3d::Up());
}

TEST(SeatGravityThroughLink, TheyGetOutOnTheWallTheyDroveOntoAndStandThere)
{
    RoadOnward road({ "", kOntoTheWall, LinkGravity::Carried });
    road.ParkBeforeTheDoor(1.0f);
    ASSERT_TRUE(road.DriveUntil(0.3f, [&] {
        return road.IsAcross(road.Car) && ApertureSignedDistance(road.Door().FrameB, road.MiddleOfTheCar()) > 5.0f;
    }));
    road.Stick = Vec2d::Zero();
    road.Handbrake = true;
    road.Tick(120);
    road.Entities().TryGet<Seat>(road.Beside)->Exit = Vec3d(1.5f, 0.0f, 0.0f);
    for (const EntityId occupant : road.Occupants())
        ASSERT_TRUE(road.Leave(occupant).Accepted());
    road.Tick(60);
    const Transform3f toTheRoad = road.Door().BToA;
    for (const EntityId occupant : road.Occupants())
    {
        EXPECT_TRUE(road.Stands(occupant));
        EXPECT_EQ(UpOf(road.Reader(), occupant), road.UpAcross());
        EXPECT_NEAR(toTheRoad.TransformPoint(road.PlaceOf(occupant)).Y, SeatScene::kStand, 0.03f);
    }
}

TEST(SeatGravityThroughLink, GettingOutPartwayEachStandsOnTheirOwnSideByItsGravity)
{
    RoadOnward road({ "", kOntoTheWall, LinkGravity::Carried });
    road.ParkBeforeTheDoor(1.0f);
    road.StopPartway();
    for (const EntityId occupant : road.Occupants())
        ASSERT_TRUE(road.Leave(occupant).Accepted());
    road.Tick(60);
    EXPECT_TRUE(road.Stands(road.Driver));
    EXPECT_TRUE(road.Stands(road.Passenger));
    EXPECT_EQ(UpOf(road.Reader(), road.Driver), road.UpAcross());
    EXPECT_EQ(UpOf(road.Reader(), road.Passenger), Vec3d::Up());
}

// From the far side of the door, into a seat that is there while the middle of the car is not.
TEST(SeatGravityThroughLink, OneWhoGetsInPastTheDoorSitsByTheGravityThereAndFacesAsTheSeatDoes)
{
    for (const RoadThrough& way : RoadsThrough())
    {
        SCOPED_TRACE(way.Name);
        RoadOnward road(way);
        road.ParkBeforeTheDoor(1.0f);
        road.StopPartway();
        ASSERT_TRUE(road.Leave(road.Driver).Accepted());
        road.Tick(30);
        ASSERT_TRUE(road.IsAcross(road.Driver));
        const Quatf another = Quatf::FromAxisAngle(Vec3d::Right(), 2.0f);
        ASSERT_TRUE(SetGravityAndTurnBody(road.Entities(), road.Driver, another, { "test" }));
        ASSERT_TRUE(road.Enter(road.Driver, road.Driving).Accepted());
        road.Tick(2);
        EXPECT_TRUE(road.IsPastTheDoor(road.Driver));
        road.ExpectBothSeated();
        road.ExpectTheirGravityIsTheCars();
    }
}

// As from the console, while the driver is through and the passenger is not.
TEST(SeatGravityThroughLink, TheCarsGravityTurnedPartwayIsEachOnesAsItIsOnTheirSide)
{
    RoadOnward road({ "", kOntoTheWall, LinkGravity::Carried });
    road.ParkBeforeTheDoor(1.0f);
    road.StopPartway();
    const Quatf turn = TurnedByDegrees(0.0f, 0.0f, 180.0f);
    InheritGravityFrame(road.Entities(), road.Car, GravityFrameTurnedBy(turn));
    road.Tick();
    EXPECT_EQ(UpOf(road.Reader(), road.Passenger), Vec3d::Down());
    EXPECT_LT((UpOf(road.Reader(), road.Driver) + road.UpAcross()).Magnitude(), 1.0e-5f);
}
