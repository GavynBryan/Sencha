// Whoever sits in something that falls is under its gravity, on every wall as on the floor (docs/gameplay/seats.md,
// "Whose gravity").

#include "../support/AngleBetween.h"
#include "../support/TurnedUps.h"
#include "SeatScene.h"

#include <controller/Aim.h>
#include <math/geometry/3d/RigidMapping.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <world/GravityFrameChanges.h>
#include <world/SimulationAuthority.h>
#include <world/relocation/RelocationSerial.h>

#include <gtest/gtest.h>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace
{
const Quatf kOntoTheWall = TurnedByDegrees(0.0f, 0.0f, 90.0f);

// A parked car and two people on a floor of their own, far from the World's. All of it is turned together, so what is
// said in the floor's axes is the same whichever way the floor faces.
struct CarOnAFloorTurned : SeatScene
{
    explicit CarOnAFloorTurned(const Quatf& turn)
        : Floor(Vec3d(0.0f, 300.0f, 0.0f), CanonicalGravityFrame(turn).value(), Vec3d::One())
    {
        Block(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(60.0f, 0.5f, 60.0f));
        ParkACar(Floor * At(Vec3d(0.0f, kRide, 0.0f)), GravityFrame{ Floor.Rotation });
    }

    void Block(const Vec3d& onTheFloor, const Vec3d& halfExtents)
    {
        const EntityId block = Solid(Floor * At(onTheFloor), halfExtents, std::nullopt);
        Entities().TryGet<Collider>(block)->Friction = 1.0f;
    }
    // Standing on the floor, under its gravity.
    void DriverAndPassengerGetIn()
    {
        Driver = PlayerStanding(Floor * At(Vec3d(-3.0f, 0.0f, 0.0f)));
        Passenger = CharacterStanding(Floor * At(Vec3d(3.0f, 0.0f, 0.0f)));
        Entities().RemoveComponent<AimFacing>(Passenger);
        Tick(2);
        Board(Driver, Driving);
        Board(Passenger, Beside);
    }

    Transform3f SeenFromTheFloor(EntityId entity)
    {
        const Transform3f pose = Reader().TryGet<LocalTransform>(entity)->Value;
        const Quatf back = Floor.Rotation.Conjugate();
        return { back.RotateVector(pose.Position - Floor.Position), back * pose.Rotation, Vec3d::One() };
    }
    Vec3d FloorsUp() { return UpOf(GravityFrame{ Floor.Rotation }); }
    bool Stands(EntityId character)
    {
        return Reader().TryGet<SupportState>(character)->Kind == SupportKind::Stable;
    }

    Transform3f Floor;
    EntityId Driver;
    EntityId Passenger;
};

// One of the two, in the axes of the car. Yaw is from where the car heads.
struct SeenFromTheCar
{
    Transform3f Pose;
    AimAngles Look;
};
struct Moment
{
    std::string Name;
    Transform3f Car; // in the axes of the floor
    SeenFromTheCar Driver;
    SeenFromTheCar Passenger;
};

// A drive with a look round.
std::vector<Moment> WhatIsDoneInACar(const Quatf& turn)
{
    CarOnAFloorTurned scene(turn);
    scene.DriverAndPassengerGetIn();
    std::vector<Moment> moments;
    const auto after = [&](int ticks, const char* what) {
        scene.Tick(ticks);
        const Transform3f car = scene.SeenFromTheFloor(scene.Car);
        const auto seen = [&](EntityId who) {
            const LookOrientation& look = *scene.Reader().TryGet<LookOrientation>(who);
            return SeenFromTheCar{ InverseRigidMapping(car) * scene.SeenFromTheFloor(who),
                                   { look.Yaw - YawOfRotation(car.Rotation), look.Pitch } };
        };
        moments.push_back({ what, car, seen(scene.Driver), seen(scene.Passenger) });
    };
    after(0, "sat down");
    scene.Entities().TryGet<LookOrientation>(scene.Driver)->Yaw += 0.7f;
    scene.Entities().TryGet<LookOrientation>(scene.Passenger)->Pitch += 0.3f;
    scene.Stick = Vec2d(1.0f, 0.3f);
    after(60, "setting off");
    after(120, "round a bend");
    scene.Stick = Vec2d::Zero();
    scene.Handbrake = true;
    after(120, "stopped");
    EXPECT_TRUE(scene.Leave(scene.Driver).Accepted());
    after(60, "the driver got out");
    EXPECT_TRUE(scene.Stands(scene.Driver));
    EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
    return moments;
}

void ExpectAlike(const Transform3f& turned, const Transform3f& onTheFloor, const char* who)
{
    EXPECT_LT((turned.Position - onTheFloor.Position).Magnitude(), 0.04f) << who;
    EXPECT_LT(AngleBetween(turned.Rotation, onTheFloor.Rotation), 0.01f) << who;
}
void ExpectAlike(const SeenFromTheCar& turned, const SeenFromTheCar& onTheFloor, const char* who)
{
    ExpectAlike(turned.Pose, onTheFloor.Pose, who);
    EXPECT_NEAR(turned.Look.Yaw, onTheFloor.Look.Yaw, 0.001f) << who;
    EXPECT_NEAR(turned.Look.Pitch, onTheFloor.Look.Pitch, 0.001f) << who;
}

// The way one who sits looks, as it is drawn: leaning with what they sit in, in its own axes.
Vec3d LooksInTheCar(SeatScene& scene, EntityId occupant)
{
    const Quatf toCar = scene.PoseOf(scene.Car).Rotation.Conjugate();
    const Vec3d up = toCar.RotateVector(UpOf(scene.Reader(), occupant));
    return ShortestTurnFromUp(up).Conjugate().RotateVector(
        toCar.RotateVector(AimOf(scene.Reader(), occupant).Direction));
}
} // namespace

TEST(SeatGravity, ADriveIsTheSameOnEveryWallAndSlopeAsOnTheFloor)
{
    const std::vector<Moment> onTheFloor = WhatIsDoneInACar(Quatf::Identity());
    ASSERT_GT((onTheFloor[3].Car.Position - onTheFloor[0].Car.Position).Magnitude(), 3.0f);
    ASSERT_GT(std::abs(YawOfRotation(onTheFloor[3].Car.Rotation)), 0.5f) << "it turned";
    ASSERT_NEAR(onTheFloor[3].Driver.Look.Yaw, 0.7f, 0.05f) << "and the look with it";
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        const std::vector<Moment> turned = WhatIsDoneInACar(turn.Rotation);
        for (std::size_t i = 0; i < onTheFloor.size(); ++i)
        {
            SCOPED_TRACE(turn.Name + ", " + onTheFloor[i].Name);
            // Rounding moves a change of gear by a tick or two, so no two drives go equally far.
            EXPECT_LT((turned[i].Car.Position - onTheFloor[i].Car.Position).Magnitude(), 0.5f);
            ExpectAlike(turned[i].Driver, onTheFloor[i].Driver, "the driver");
            ExpectAlike(turned[i].Passenger, onTheFloor[i].Passenger, "the passenger");
        }
    }
}

TEST(SeatGravity, TheyGetOutAtEachSideAndOnTopAsOnTheFloor)
{
    struct Way
    {
        std::string Name;
        std::vector<Vec3d> Blocked; // sides with a wall along them, as the way there from the car
        Vec3d Out;                  // the way they get out instead
    };
    const Vec3d left = Vec3d::Left(), right = Vec3d::Right(), ahead = Vec3d::Forward(), behind = Vec3d::Backward();
    const std::vector<Way> ways{ { "at the seat's exit", {}, left },
                                 { "at the other side", { left }, right },
                                 { "in front", { left, right, behind }, ahead },
                                 { "behind", { left, right, ahead }, behind },
                                 { "on top", { left, right, ahead, behind }, Vec3d::Up() } };
    const auto getsOut = [](const Quatf& turn, const Way& way) {
        CarOnAFloorTurned scene(turn);
        for (const Vec3d& side : way.Blocked)
        {
            const Vec3d across = Vec3d(std::abs(side.X), 0.0f, std::abs(side.Z));
            const Vec3d half = across * 0.5f + Vec3d(std::abs(side.Z) * 1.4f, 2.0f, std::abs(side.X) * 2.4f);
            scene.Block(side * (std::abs(side.X) * 1.5f + std::abs(side.Z) * 2.6f) + Vec3d(0.0f, 2.0f, 0.0f), half);
        }
        scene.Driver = scene.PlayerStanding(scene.Floor * scene.At(Vec3d(-8.0f, 0.0f, 0.0f)));
        scene.Tick(2);
        scene.Board(scene.Driver, scene.Driving);
        EXPECT_TRUE(scene.Leave(scene.Driver).Accepted());
        scene.Tick(60);
        EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
        EXPECT_TRUE(scene.Stands(scene.Driver));
        EXPECT_EQ(UpOf(scene.Reader(), scene.Driver), scene.FloorsUp());
        return scene.SeenFromTheFloor(scene.Driver);
    };
    for (const Way& way : ways)
    {
        const Transform3f onTheFloor = getsOut(Quatf::Identity(), way);
        const Vec3d fromTheCar = onTheFloor.Position - Vec3d(0.0f, SeatScene::kRide, 0.0f);
        ASSERT_GT(fromTheCar.Dot(way.Out), 1.0f) << way.Name;
        for (const TurnedUp& turn : TurnsOntoAnything())
        {
            SCOPED_TRACE(way.Name + ", " + turn.Name);
            ExpectAlike(getsOut(turn.Rotation, way), onTheFloor, "the driver");
        }
    }
}

TEST(SeatGravity, WhoGetsInFromAnotherGravityTakesTheCarsAndKeepsItWhenTheyGetOut)
{
    const Quatf ontoTheCeiling = TurnedByDegrees(180.0f, 0.0f, 0.0f);
    for (const auto& [name, theirs, cars] : { std::tuple("from the floor", Quatf::Identity(), kOntoTheWall),
                                              std::tuple("from the ceiling", ontoTheCeiling, kOntoTheWall),
                                              std::tuple("from a wall", kOntoTheWall, Quatf::Identity()) })
    {
        SCOPED_TRACE(name);
        CarOnAFloorTurned scene(cars);
        const Transform3f feet{ scene.Floor.TransformPoint(Vec3d(-4.0f, 3.0f, 0.0f)), theirs, Vec3d::One() };
        scene.Driver = scene.PlayerStanding(feet);
        ASSERT_TRUE(scene.Enter(scene.Driver, scene.Driving).Accepted());
        scene.Tick();
        EXPECT_TRUE(SameFrameBytes(GravityFrameOf(scene.Reader(), scene.Driver), { scene.Floor.Rotation }));
        EXPECT_LT((LooksInTheCar(scene, scene.Driver) - Vec3d::Forward()).Magnitude(), 1.0e-3f);
        const GravityFrameChange* change = LastGravityFrameChange(scene.Reader(), scene.Driver);
        ASSERT_NE(change, nullptr);
        EXPECT_EQ(change->Cause, "seat");
        EXPECT_EQ(change->Source, scene.Driving);
        const Transform3f sits = scene.SeenFromTheFloor(scene.Driver);
        EXPECT_LT((sits.Rotation.RotateVector(Vec3d::Up()) - Vec3d::Up()).Magnitude(), 1.0e-4f) << "upright at once";

        ASSERT_TRUE(scene.Leave(scene.Driver).Accepted());
        scene.Tick(60);
        EXPECT_TRUE(scene.Stands(scene.Driver));
        EXPECT_NEAR(scene.SeenFromTheFloor(scene.Driver).Position.Y, SeatScene::kStand, 0.02f);
        InheritGravityFrame(scene.Entities(), scene.Car, GravityFrameTurnedBy(TurnedByDegrees(20.0f, 0.0f, 0.0f)));
        scene.Tick(2);
        EXPECT_EQ(UpOf(scene.Reader(), scene.Driver), scene.FloorsUp()) << "theirs now, whatever becomes of the car's";
    }
}

// On a chair of its own, one that is solid, and one on a lift, which is moved and falls no way.
TEST(SeatGravity, ASeatThatFallsWithNothingLeavesTheirGravity)
{
    SeatScene scene;
    const EntityId bench = scene.Solid(SeatScene::At(Vec3d(20.0f, 0.3f, 0.0f)), Vec3d(1.0f, 0.3f, 0.3f), std::nullopt);
    const EntityId lift =
        scene.Solid(SeatScene::At(Vec3d(30.0f, 1.0f, 0.0f)), Vec3d(1.0f, 0.3f, 1.0f), BodyMotion::Kinematic);
    const EntityId alone = scene.Place(SeatScene::At(Vec3d(40.0f, 1.0f, 0.0f)));
    scene.Entities().AddComponent<Seat>(alone, Seat{});
    for (const EntityId seat : { scene.SeatIn(bench, Vec3d(0.0f, 1.0f, 0.0f), false),
                                 scene.SeatIn(lift, Vec3d(0.0f, 1.0f, 0.0f), false), alone })
    {
        const EntityId sitter =
            scene.CharacterStanding({ Vec3d(20.0f, 8.0f, 0.0f), kOntoTheWall, Vec3d::One() });
        ASSERT_TRUE(scene.Enter(sitter, seat).Accepted());
        scene.Tick(5);
        EXPECT_TRUE(scene.IsIn(sitter, seat));
        EXPECT_TRUE(SameFrameBytes(GravityFrameOf(scene.Reader(), sitter), GravityFrameTurnedBy(kOntoTheWall)));
    }
}

// The gravity of the car is turned under them, as from the console. It is still where it was in that tick, and so is
// what they see.
TEST(SeatGravity, WhenTheCarsGravityTurnsTheirsDoesInTheSameTickAndTheirViewStays)
{
    const Quatf alsoTurnedAboutUp = Quatf::FromAxisAngle(Vec3d::Up(), 0.9f);
    CarOnAFloorTurned scene(alsoTurnedAboutUp);
    scene.DriverAndPassengerGetIn();
    scene.Entities().TryGet<LookOrientation>(scene.Driver)->Yaw += 1.1f;
    scene.Entities().TryGet<LookOrientation>(scene.Driver)->Pitch = -0.4f;
    scene.Tick(2);
    for (const Quatf& turn : { TurnedByDegrees(90.0f, 0.0f, 0.0f), kOntoTheWall, Quatf::Identity() })
    {
        InheritGravityFrame(scene.Entities(), scene.Car, GravityFrameTurnedBy(turn));
        const Vec3d driver = LooksInTheCar(scene, scene.Driver);
        const Vec3d passenger = LooksInTheCar(scene, scene.Passenger);
        const std::uint32_t snaps = RelocationSerialOf(scene.Reader(), scene.Driver);
        scene.Tick();
        for (const EntityId occupant : { scene.Driver, scene.Passenger })
            EXPECT_EQ(UpOf(scene.Reader(), occupant), UpOf(scene.Reader(), scene.Car));
        EXPECT_LT((LooksInTheCar(scene, scene.Driver) - driver).Magnitude(), 0.02f);
        EXPECT_LT((LooksInTheCar(scene, scene.Passenger) - passenger).Magnitude(), 0.02f);
        EXPECT_EQ(RelocationSerialOf(scene.Reader(), scene.Driver), snaps);
        EXPECT_TRUE(scene.IsIn(scene.Driver, scene.Driving));
        // Back on its wheels for the next, without the fall.
        const Vec3d floating = scene.Floor.TransformPoint(Vec3d(0.0f, 20.0f, 0.0f));
        scene.Simulation().TeleportBody(scene.BodyOf(scene.Car), floating, turn);
        scene.Tick();
    }
}

TEST(SeatGravity, ASaveMadeAtTheWheelOnAWallDrivesOnThere)
{
    CarOnAFloorTurned scene(kOntoTheWall);
    scene.DriverAndPassengerGetIn();
    scene.Entities().TryGet<LookOrientation>(scene.Driver)->Yaw += 0.8f;
    scene.Stick = Vec2d(0.0f, 0.4f);
    scene.Tick(60);
    const PersistentEntityId car = scene.Ref(scene.Car).Target;
    const PersistentEntityId seat = scene.Ref(scene.Driving).Target;
    const PersistentEntityId driver = scene.Ref(scene.Driver).Target;
    const GravityFrame frame = GravityFrameOf(scene.Reader(), scene.Driver);
    const float yaw = scene.YawOf(scene.Driver);
    const std::vector<JsonValue> saved = scene.Save(SeatScene::kHere);
    scene.Unload(SeatScene::kHere);
    scene.Characters.clear();
    scene.Wake(SeatScene::kHere);
    scene.Load(saved, SeatScene::kHere);
    scene.Entities().AddComponent<Parent>(scene.Find(seat), { scene.Find(car) });
    scene.Car = scene.Find(car);
    scene.Driver = scene.Find(driver);
    scene.Entities().AddComponent<InputActionSourceRef>(scene.Driver, InputActionSourceRef{});
    for (int tick = 0; tick < 30; ++tick)
    {
        scene.Tick();
        ASSERT_TRUE(SameFrameBytes(GravityFrameOf(scene.Reader(), scene.Driver), frame)) << tick;
        ASSERT_NEAR(scene.YawOf(scene.Driver), yaw, 0.05f) << tick;
    }
    EXPECT_TRUE(scene.IsIn(scene.Driver, scene.Find(seat)));
    EXPECT_NEAR(scene.SeenFromTheFloor(scene.Car).Position.Y, SeatScene::kRide, 0.05f);
}

// As when it blows up under them.
TEST(SeatGravity, WhenTheCarGoesFromUnderThemOnAWallTheyDropOntoTheWall)
{
    CarOnAFloorTurned scene(kOntoTheWall);
    scene.DriverAndPassengerGetIn();
    scene.Entities().DestroyEntity(scene.Car);
    scene.Tick(60);
    for (const EntityId character : { scene.Driver, scene.Passenger })
    {
        EXPECT_TRUE(scene.IsOnFoot(character));
        EXPECT_TRUE(scene.Stands(character));
        EXPECT_EQ(UpOf(scene.Reader(), character), scene.FloorsUp());
        EXPECT_NEAR(scene.SeenFromTheFloor(character).Position.Y, SeatScene::kStand, 0.02f);
    }
}

// One side of it is the ground, so they climb out over the other, and slide off it.
TEST(SeatGravity, OutOfACarOnItsSideTheyStandUprightOnTheFloor)
{
    for (const float roll : { 90.0f, -90.0f })
    {
        SCOPED_TRACE(roll);
        SeatScene scene;
        scene.ParkACar(SeatScene::At(Vec3d(0.0f, 0.95f, 0.0f), TurnedByDegrees(0.0f, 0.0f, roll)));
        const Vec3d carsUp = scene.PoseOf(scene.Car).Rotation.RotateVector(Vec3d::Up());
        ASSERT_LT(std::abs(carsUp.Y), 0.3f) << "it lies on its side";
        const EntityId driver = scene.Player(Vec3d(-5.0f, 0.0f, 0.0f));
        scene.Tick(2);
        scene.Board(driver, scene.Driving);
        ASSERT_TRUE(scene.Leave(driver).Accepted());
        scene.Tick(180);
        EXPECT_TRUE(scene.IsOnFoot(driver));
        EXPECT_EQ(scene.Reader().TryGet<SupportState>(driver)->Kind, SupportKind::Stable);
        EXPECT_EQ(UpOf(scene.Reader(), driver), Vec3d::Up());
        EXPECT_NEAR(scene.Middle(driver).Y, SeatScene::kStand, 0.02f);
    }
}

// There it comes from the machine that decides, with the car's.
TEST(SeatGravity, AMachineThatOnlyFollowsGivesNobodyAGravity)
{
    CarOnAFloorTurned scene(kOntoTheWall);
    scene.Entities().SetResource(SimulationAuthority{ .Authoritative = false });
    scene.Driver = scene.Player(Vec3d(-3.0f, 0.0f, 0.0f));
    scene.Entities().AddComponent<SeatOccupancy>(scene.Driver, SeatOccupancy{ scene.Named(scene.Driving) });
    scene.Tick(3);
    ASSERT_TRUE(scene.IsIn(scene.Driver, scene.Driving));
    EXPECT_EQ(UpOf(scene.Reader(), scene.Driver), Vec3d::Up());
}
