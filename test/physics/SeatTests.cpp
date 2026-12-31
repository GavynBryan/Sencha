// Sitting in a vehicle, driving it and getting out (docs/gameplay/seats.md).

#include "SeatScene.h"

#include <controller/Aim.h>
#include <core/json/JsonStringify.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/CharacterTickStep.h>
#include <time/ActorTime.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
constexpr float kPi = std::numbers::pi_v<float>;

// A player in the driving seat of a parked car.
struct Driven : SeatScene
{
    Driven()
    {
        ParkACar();
        Driver = Player(Vec3d(-3.0f, 0.0f, 0.0f));
        Tick(2);
        Board(Driver, Driving);
    }
    EntityId Driver;
};

// The same with a wall of `thickness` along one side of the car, its near face `beside` metres from the
// middle of it.
void Wall(SeatScene& scene, float side, float beside, float thickness = 1.0f)
{
    (void)scene.Solid(SeatScene::At(Vec3d(side * (beside + 0.5f * thickness), 2.0f, 0.0f)),
                      Vec3d(0.5f * thickness, 2.0f, 20.0f), std::nullopt);
}
} // namespace

TEST(Seat, WhoSitsStaysInItWhateverTheCarDoes)
{
    Driven scene;
    EXPECT_TRUE(scene.IsIn(scene.Driver, scene.Driving));
    scene.Stick = Vec2d(0.7f, 1.0f);
    for (int tick = 0; tick < 300; ++tick)
    {
        scene.Tick();
        ASSERT_TRUE(scene.IsIn(scene.Driver, scene.Driving)) << tick;
    }
    EXPECT_GT(scene.PoseOf(scene.Car).Position.Magnitude(), 5.0f);
    EXPECT_NEAR((scene.VelocityOf(scene.Driver) - scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Car))).Magnitude(),
                0.0f, 1.0f);
}

TEST(Seat, ACharacterInTheCarDoesNotHoldItBack)
{
    const auto driveFor = [](bool withPassenger) {
        Driven scene;
        if (withPassenger)
            scene.Board(scene.Character(Vec3d(3.0f, 0.0f, 0.0f)), scene.Beside);
        else
            scene.Tick(2);
        scene.Stick = Vec2d(0.0f, 1.0f);
        scene.Tick(120);
        return scene.PoseOf(scene.Car).Position;
    };
    EXPECT_EQ(driveFor(true), driveFor(false));
}

TEST(Seat, TheDriversInputIsTheVehiclesControls)
{
    Driven scene;
    scene.Stick = Vec2d(-0.25f, 0.5f);
    scene.Handbrake = true;
    scene.Tick();
    EXPECT_EQ(scene.Controls(scene.Car), (VehicleControls{ .Steering = -0.25f, .Throttle = 0.5f, .Handbrake = 1.0f }));

    scene.Handbrake = false;
    scene.Tick(120);
    ASSERT_TRUE(scene.Leave(scene.Driver).Accepted());
    scene.Tick();
    EXPECT_EQ(scene.Controls(scene.Car), (VehicleControls{ .Handbrake = 1.0f })) << "parked, not driving on";
}

TEST(Seat, ADriverWhoseTimeIsStoppedLetsTheVehicleGo)
{
    Driven scene;
    scene.Stick = Vec2d(-0.25f, 0.5f);
    scene.Tick();
    scene.Entities().TryGet<ActorTime>(scene.Driver)->ScaleQ16 = 0;
    scene.Tick();
    EXPECT_EQ(scene.Controls(scene.Car), (VehicleControls{ .Handbrake = 1.0f }));

    scene.Entities().TryGet<ActorTime>(scene.Driver)->ScaleQ16 = kActorTimeOne;
    scene.Tick();
    EXPECT_FLOAT_EQ(scene.Controls(scene.Car).Throttle, 0.5f) << "still in the seat, and driving again";
}

TEST(Seat, OnlyOneThatInputSteersDrivesByIt)
{
    SeatScene scene;
    scene.ParkACar();
    const EntityId passenger = scene.Player(Vec3d(3.0f, 0.0f, 0.0f));
    const EntityId other = scene.Character(Vec3d(-3.0f, 0.0f, 0.0f));
    scene.Board(passenger, scene.Beside);
    scene.Board(other, scene.Driving);
    const VehicleControls own{ .Throttle = 0.3f };
    scene.Steer(scene.Car, own);
    scene.Stick = Vec2d(1.0f, 1.0f);
    scene.Tick(10);
    EXPECT_EQ(scene.Controls(scene.Car), own) << "what drives without input writes the controls itself";
}

TEST(Seat, OneWhoLosesControlParksTheCar)
{
    Driven scene;
    scene.Stick = Vec2d(0.0f, 1.0f);
    scene.Tick(30);
    scene.Entities().RemoveComponent<InputActionSourceRef>(scene.Driver);
    scene.Tick();
    EXPECT_EQ(scene.Controls(scene.Car), (VehicleControls{ .Handbrake = 1.0f }));
    EXPECT_TRUE(scene.IsIn(scene.Driver, scene.Driving)) << "and stays in it";
}

TEST(Seat, TheLookGoesRoundWithTheCar)
{
    Driven scene;
    EXPECT_NEAR(scene.YawOf(scene.Driver), 0.0f, 1e-3f) << "it sits facing forward";
    scene.Entities().TryGet<LookOrientation>(scene.Driver)->Yaw += 0.5f;
    scene.Stick = Vec2d(1.0f, 0.15f); // any faster and it rolls over
    float turned = 0.0f;
    float before = YawOfRotation(scene.PoseOf(scene.Car).Rotation);
    for (int tick = 0; tick < 1600; ++tick)
    {
        scene.Tick();
        const float now = YawOfRotation(scene.PoseOf(scene.Car).Rotation);
        turned += std::remainder(now - before, 2.0f * kPi);
        before = now;
    }
    ASSERT_GT(std::abs(turned), 2.0f * kPi) << "the car has to have gone right round";
    EXPECT_NEAR(scene.YawOf(scene.Driver) - 0.5f, turned, 0.02f);
}

TEST(Seat, TumblingTurnsNoOneRound)
{
    for (const Vec3d& spin : { Vec3d(0.0f, 0.0f, 6.0f), Vec3d(6.0f, 0.0f, 0.0f) }) // sideways, and end over end
    {
        SCOPED_TRACE(spin.X);
        Driven scene;
        const PhysicsBodyId car = scene.BodyOf(scene.Car);
        scene.Simulation().TeleportBody(car, Vec3d(0.0f, 50.0f, 0.0f), Quatf::Identity());
        scene.Simulation().SetAngularVelocity(car, spin);
        float before = 0.0f;
        for (int tick = 0; tick < 90; ++tick)
        {
            scene.Tick();
            const float yaw = scene.YawOf(scene.Driver);
            ASSERT_LT(std::abs(yaw - before), 0.1f) << tick;
            before = yaw;
        }
    }
}

TEST(Seat, EnteringAVehicleTakesTheDrivingSeatAndThenTheNearest)
{
    SeatScene scene;
    scene.ParkACar();
    const EntityId back = scene.SeatIn(scene.Car, Vec3d(0.4f, 0.5f, 1.2f), false);
    const EntityId first = scene.Character(Vec3d(3.0f, 0.0f, 0.0f));
    const EntityId second = scene.Character(Vec3d(3.0f, 0.0f, 1.5f));
    const EntityId third = scene.Character(Vec3d(3.0f, 0.0f, 3.0f));
    const EntityId late = scene.Character(Vec3d(-3.0f, 0.0f, 0.0f));
    for (const EntityId character : { first, second, third })
        scene.Board(character, scene.Car);
    EXPECT_TRUE(scene.IsIn(first, scene.Driving));
    EXPECT_TRUE(scene.IsIn(second, back));
    EXPECT_TRUE(scene.IsIn(third, scene.Beside));
    EXPECT_TRUE(Refused(scene.Enter(late, scene.Car), SeatRefusal::Taken));
    EXPECT_TRUE(Refused(scene.Enter(late, back), SeatRefusal::Taken));
    EXPECT_TRUE(Refused(scene.Enter(first, scene.Car), SeatRefusal::AlreadySeated));
    EXPECT_TRUE(Refused(scene.Enter(late, scene.Floor), SeatRefusal::NoSeat));
    EXPECT_TRUE(Refused(scene.Enter(scene.Crate(Vec3d(9.0f, 0.5f, 0.0f)), scene.Car), SeatRefusal::NotCharacter));
    EXPECT_TRUE(Refused(scene.Leave(late), SeatRefusal::NotSeated));
}

TEST(Seat, LeavingPutsThemOnTheirFeetAtTheSeatsExit)
{
    Driven scene;
    ASSERT_TRUE(scene.Leave(scene.Driver).Accepted());
    scene.Tick(30);
    EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
    const Vec3d at = scene.Middle(scene.Driver);
    EXPECT_NEAR(at.X, SeatScene::kDriver.X - 1.5f, 0.02f);
    EXPECT_NEAR(at.Y, SeatScene::kStand, 0.02f);
    EXPECT_EQ(scene.Reader().TryGet<SupportState>(scene.Driver)->Kind, SupportKind::Stable);
}

TEST(Seat, LeavingTakesTheOtherSideWhereTheExitHasNoRoom)
{
    for (const float thickness : { 1.0f, 0.1f }) // too thin to fill the exit, and still in the way to it
    {
        SCOPED_TRACE(thickness);
        Driven scene;
        Wall(scene, -1.0f, 1.2f, thickness);
        scene.Tick(2);
        ASSERT_TRUE(scene.Leave(scene.Driver).Accepted());
        scene.Tick(30);
        EXPECT_GT(scene.Middle(scene.Driver).X, 0.9f);
        EXPECT_NEAR(scene.Middle(scene.Driver).Y, SeatScene::kStand, 0.02f);
    }
}

TEST(Seat, WithWallsAtBothSidesTheyGetOutBehindOrInFront)
{
    Driven scene;
    Wall(scene, -1.0f, 1.0f);
    Wall(scene, 1.0f, 1.0f);
    scene.Tick(2);
    ASSERT_TRUE(scene.Leave(scene.Driver).Accepted());
    scene.Tick(30);
    EXPECT_GT(std::abs(scene.Middle(scene.Driver).Z), 2.0f);
    EXPECT_NEAR(scene.Middle(scene.Driver).Y, SeatScene::kStand, 0.02f);
}

TEST(Seat, TheyStayInWhereNothingHasRoom)
{
    Driven scene;
    Wall(scene, -1.0f, 1.0f);
    Wall(scene, 1.0f, 1.0f);
    for (const float end : { -1.0f, 1.0f })
        (void)scene.Solid(SeatScene::At(Vec3d(0.0f, 2.0f, end * 2.6f)), Vec3d(1.0f, 2.0f, 0.5f), std::nullopt);
    (void)scene.Solid(SeatScene::At(Vec3d(0.0f, 2.6f, 0.0f)), Vec3d(1.0f, 0.2f, 2.1f), std::nullopt);
    scene.Tick(2);
    EXPECT_TRUE(Refused(scene.Leave(scene.Driver), SeatRefusal::NoRoom));
    scene.Tick(5);
    EXPECT_TRUE(scene.IsIn(scene.Driver, scene.Driving));
}

TEST(Seat, LeavingAMovingCarKeepsItsSpeed)
{
    Driven scene;
    scene.Stick = Vec2d(0.0f, 1.0f);
    scene.Tick(120);
    const float speed = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Car)).Magnitude();
    ASSERT_GT(speed, 5.0f);
    ASSERT_TRUE(scene.Leave(scene.Driver).Accepted());
    scene.Tick();
    EXPECT_NEAR(scene.VelocityOf(scene.Driver).Magnitude(), speed, 0.5f);
    EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
}

TEST(Seat, ASlopeIsNoHindrance)
{
    for (const float degrees : { -20.0f, 20.0f })
    {
        SCOPED_TRACE(degrees);
        SeatScene scene;
        const Quatf lean = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(degrees));
        (void)scene.Solid(SeatScene::At(Vec3d(0.0f, 20.0f, 0.0f), lean), Vec3d(30.0f, 0.5f, 30.0f), std::nullopt);
        scene.ParkACar(SeatScene::At(Vec3d(0.0f, 20.0f, 0.0f) + lean.RotateVector(Vec3d(0.0f, 1.4f, 0.0f)), lean));
        const EntityId driver = scene.Player(Vec3d(-3.0f, 0.0f, 0.0f));
        scene.Board(driver, scene.Driving);
        ASSERT_TRUE(scene.Leave(driver).Accepted());
        scene.Tick(30);
        EXPECT_GT(scene.Middle(driver).Y, 15.0f);
        EXPECT_TRUE(scene.IsOnFoot(driver));
    }
}

TEST(Seat, OneWhoseSeatOrCarIsGoneGoesOnFootFromThere)
{
    for (const auto& [seatGoes, carGoes] : { std::pair(true, true), std::pair(true, false), std::pair(false, true) })
    {
        SCOPED_TRACE(testing::Message() << "seat " << seatGoes << ", car " << carGoes);
        Driven scene;
        const Vec3d at = scene.Middle(scene.Driver);
        if (seatGoes)
            scene.Entities().DestroyEntity(scene.Driving);
        if (carGoes)
            scene.Entities().DestroyEntity(scene.Car);
        scene.Tick();
        EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
        // A car that is still there pushes them out of it.
        EXPECT_LT((scene.Middle(scene.Driver) - at).Magnitude(), carGoes ? 0.1f : 1.5f);
    }
}

TEST(Seat, OneWhoseSeatGoesBeforeTheySatInItIsNotKeptWaiting)
{
    SeatScene scene;
    scene.ParkACar();
    const EntityId late = scene.Character(Vec3d(-3.0f, 0.0f, 0.0f));
    ASSERT_TRUE(scene.Enter(late, scene.Driving).Accepted());
    scene.Entities().DestroyEntity(scene.Driving);
    scene.Tick();
    EXPECT_TRUE(scene.IsOnFoot(late));
}

TEST(Seat, WhatIsNoSeatHoldsNoOne)
{
    SeatScene scene;
    const EntityId character = scene.Character(Vec3d::Zero());
    scene.Entities().AddComponent<SeatOccupancy>(character, SeatOccupancy{ scene.Named(scene.Floor) });
    scene.Tick();
    EXPECT_TRUE(scene.IsOnFoot(character));
}

TEST(Seat, LeavingAfterTheSeatsWereSettledIsNotUndone)
{
    Driven scene;
    scene.AfterSettling = [&] { EXPECT_TRUE(scene.Leave(scene.Driver).Accepted()); };
    scene.Tick();
    scene.AfterSettling = {};
    EXPECT_GT((scene.Middle(scene.Driver) - ComposeWorldTransform(scene.Reader(), scene.Driving).Position).Magnitude(), 1.0f);
    scene.Tick();
    EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
}

TEST(Seat, ABodyThatFollowsNoAimFacesAsTheSeatDoesAndStaysUpright)
{
    SeatScene scene;
    scene.ParkACar();
    const EntityId rider = scene.Character(Vec3d(-3.0f, 0.0f, 0.0f));
    scene.Entities().RemoveComponent<AimFacing>(rider);
    scene.Board(rider, scene.Driving);
    const Quatf leaning = Quatf::FromPitchYawRoll(0.3f, 1.2f, 0.5f);
    scene.Simulation().TeleportBody(scene.BodyOf(scene.Car), Vec3d(0.0f, 3.0f, 0.0f), leaning);
    scene.Tick();
    const Quatf turned = scene.Reader().TryGet<LocalTransform>(rider)->Value.Rotation;
    EXPECT_NEAR(turned.RotateVector(Vec3d::Up()).Y, 1.0f, 1e-5f);
    EXPECT_NEAR(YawOfRotation(turned), YawOfRotation(scene.PoseOf(scene.Car).Rotation), 1e-3f);
}

TEST(Seat, OneWhoIsGoneLeavesTheSeatFreeAndTheCarParked)
{
    Driven scene;
    scene.Stick = Vec2d(0.0f, 1.0f);
    scene.Tick(10);
    scene.Entities().DestroyEntity(scene.Driver);
    scene.Tick();
    EXPECT_EQ(scene.Controls(scene.Car), (VehicleControls{ .Handbrake = 1.0f }));
    const EntityId next = scene.Character(Vec3d(-6.0f, 0.0f, 0.0f));
    EXPECT_TRUE(scene.Enter(next, scene.Car).Accepted());
}

TEST(Seat, ATeleportTakesThemOutOfIt)
{
    Driven scene;
    Transform3f away = Transform3f::Identity();
    away.Position = Vec3d(20.0f, 0.0f, 0.0f);
    (void)RelocateEntity(scene.Entities(), scene.Driver, RigidRelocation{ .Mapping = away });
    const Vec3d at = scene.Middle(scene.Driver);
    scene.Tick();
    EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
    EXPECT_LT((scene.Middle(scene.Driver) - at).Magnitude(), 0.1f);

    Driven other;
    (void)RelocateEntity(other.Entities(), other.Car, RigidRelocation{ .Mapping = away });
    other.Tick();
    EXPECT_TRUE(other.IsOnFoot(other.Driver)) << "and when it is the car that goes";
}

TEST(Seat, ACarTeleportedPartwayThroughATickLeavesThemWhereTheySat)
{
    Driven scene;
    Transform3f away = Transform3f::Identity();
    away.Position = Vec3d(20.0f, 0.0f, 0.0f);
    const Vec3d at = scene.Middle(scene.Driver);
    scene.AfterSettling = [&] {
        (void)RelocateEntity(scene.Entities(), scene.Car, RigidRelocation{ .Mapping = away });
    };
    scene.Tick();
    scene.AfterSettling = {};
    scene.Tick();
    EXPECT_TRUE(scene.IsOnFoot(scene.Driver));
    EXPECT_LT((scene.Middle(scene.Driver) - at).Magnitude(), 0.1f);
    EXPECT_LT(scene.VelocityOf(scene.Driver).Magnitude(), 1.0f);
}

TEST(Seat, OfTwoThatDataPutsInOneSeatOneStays)
{
    Driven scene;
    const EntityId second = scene.Character(Vec3d(3.0f, 0.0f, 0.0f));
    scene.Entities().AddComponent<SeatOccupancy>(second, SeatOccupancy{ scene.Named(scene.Driving) });
    scene.Tick(2);
    EXPECT_TRUE(scene.IsIn(scene.Driver, scene.Driving));
    EXPECT_TRUE(scene.IsOnFoot(second));
}

TEST(Seat, NoOneIsHeldByTheSeatedModeAlone)
{
    SeatScene scene;
    const EntityId character = scene.Character(Vec3d::Zero());
    scene.Tick(2);
    ASSERT_TRUE(RequestLocomotionMode(scene.Entities(), character, scene.Modes().Find(kSeatedMode)->Id,
                                      ModeRequestClass::Explicit));
    scene.Tick(2);
    EXPECT_TRUE(scene.IsOnFoot(character));
}

// Such a character is stepped by itself, outside the pool's own drive.
TEST(Seat, AStepInTimeOfItsOwnLeavesWhoSitsInIt)
{
    Driven scene;
    scene.Stick = Vec2d(0.0f, 1.0f);
    scene.Tick(60);
    const Vec3d at = scene.Middle(scene.Driver);
    ASSERT_GT(scene.VelocityOf(scene.Driver).Magnitude(), 1.0f);
    StepScaledCharacterTick(scene.Entities(), &scene.Step.GetCharacterMovers(), scene.Driver,
                            MovementIntent{ .WishDir = Vec3d::Right() }, 0, SeatScene::kDt, kActorTimeOne / 2);
    EXPECT_EQ(scene.Middle(scene.Driver), at);
}

TEST(Seat, WhoCrouchesSitsUpStraight)
{
    SeatScene scene;
    scene.ParkACar();
    const EntityId driver = scene.Player(Vec3d(-3.0f, 0.0f, 0.0f));
    scene.Entities().TryGet<MovementIntent>(driver)->Crouch = true;
    scene.Tick(20);
    ASSERT_LT(scene.Reader().TryGet<CharacterController>(driver)->Height, 1.5f);
    scene.Board(driver, scene.Driving);
    scene.Tick(20);
    EXPECT_FLOAT_EQ(scene.Reader().TryGet<CharacterController>(driver)->Height, 1.8f);
    EXPECT_TRUE(scene.IsIn(driver, scene.Driving));
}

TEST(Seat, ASaveMidDriveDrivesOn)
{
    Driven scene;
    scene.Stick = Vec2d(0.2f, 1.0f);
    scene.Tick(60);
    scene.Entities().TryGet<LookOrientation>(scene.Driver)->Yaw += 0.4f;
    const PersistentEntityId driver = scene.Ref(scene.Driver).Target;
    const PersistentEntityId seat = scene.Ref(scene.Driving).Target;
    const Vec3d at = scene.Middle(scene.Driver);
    const float yaw = scene.YawOf(scene.Driver);
    const PersistentEntityId car = scene.Ref(scene.Car).Target;
    const std::vector<JsonValue> saved = scene.Save(SeatScene::kHere);
    scene.Unload(SeatScene::kHere);
    scene.Characters.clear();
    scene.Wake(SeatScene::kHere);
    scene.Load(saved, SeatScene::kHere);

    // Whoever makes a saved entity again gives it its parent.
    scene.Entities().AddComponent<Parent>(scene.Find(seat), { scene.Find(car) });
    const EntityId loaded = scene.Find(driver);
    ASSERT_TRUE(loaded.IsValid());
    scene.Entities().AddComponent<InputActionSourceRef>(loaded, InputActionSourceRef{});
    scene.Tick();
    EXPECT_TRUE(scene.Reader().HasComponent<CharacterMoverSuspended>(loaded));
    EXPECT_TRUE(scene.IsIn(loaded, scene.Find(seat)));
    EXPECT_LT((scene.Middle(loaded) - at).Magnitude(), 1.0f) << "a tick's drive away";
    EXPECT_NEAR(scene.YawOf(loaded), yaw, 0.05f);
    scene.Tick(30);
    EXPECT_TRUE(scene.IsIn(loaded, scene.Find(seat)));
    EXPECT_FLOAT_EQ(scene.Controls(scene.Find(car)).Throttle, 1.0f);
}

// The rest of the zone comes a few ticks after whoever sits in it.
TEST(Seat, OneWhoLoadsBeforeTheirSeatStillLooksAsTheyDidWhenItComes)
{
    Driven scene;
    scene.Entities().TryGet<LookOrientation>(scene.Driver)->Yaw = 0.6f;
    scene.Tick(2);
    const PersistentEntityId driver = scene.Ref(scene.Driver).Target;
    const PersistentEntityId seat = scene.Ref(scene.Driving).Target;
    const PersistentEntityId car = scene.Ref(scene.Car).Target;
    std::vector<JsonValue> rest = scene.Save(SeatScene::kHere);
    const auto [later, end] = std::ranges::partition(rest, [](const JsonValue& record) {
        return JsonStringify(record).find("SeatOccupancy") == std::string::npos;
    });
    const std::vector<JsonValue> first(later, end);
    rest.erase(later, end);
    ASSERT_EQ(first.size(), 1u);
    scene.Unload(SeatScene::kHere);
    scene.Characters.clear();
    scene.Wake(SeatScene::kHere);
    scene.Load(first, SeatScene::kHere);
    scene.Tick(3);
    scene.Load(rest, SeatScene::kHere);
    scene.Entities().AddComponent<Parent>(scene.Find(seat), { scene.Find(car) });
    scene.Tick(2);
    EXPECT_TRUE(scene.IsIn(scene.Find(driver), scene.Find(seat)));
    EXPECT_NEAR(scene.YawOf(scene.Find(driver)), 0.6f, 0.01f);
}

TEST(Seat, OneWhoChangesSeatsWithinATickFacesAsTheNewOneDoes)
{
    Driven scene;
    const EntityId backward =
        scene.SeatIn(scene.Car, Vec3d(0.4f, 0.5f, 1.2f), false, Quatf::FromAxisAngle(Vec3d::Up(), kPi));
    ASSERT_TRUE(scene.Leave(scene.Driver).Accepted());
    ASSERT_TRUE(scene.Enter(scene.Driver, backward).Accepted());
    scene.Tick();
    EXPECT_TRUE(scene.IsIn(scene.Driver, backward));
    EXPECT_NEAR(std::abs(std::remainder(scene.YawOf(scene.Driver), 2.0f * kPi)), kPi, 0.01f);
}

TEST(Seat, OneWhoseSeatIsNotHereYetWaitsAndMayGetUp)
{
    Driven scene;
    scene.Entities().TryGet<SeatOccupancy>(scene.Driver)->Seat = { {}, PersistentEntityId{ 999999 } };
    const EntityId waiting = scene.Character(Vec3d(5.0f, 3.0f, 0.0f));
    scene.Entities().AddComponent<SeatOccupancy>(waiting, SeatOccupancy{ { {}, PersistentEntityId{ 999999 } } });
    scene.Tick();
    const Vec3d at = scene.Middle(waiting);
    scene.Tick(20);
    EXPECT_EQ(scene.Middle(waiting), at) << "it does not fall meanwhile";
    ASSERT_TRUE(scene.Leave(waiting).Accepted());
    scene.Tick();
    EXPECT_TRUE(scene.IsOnFoot(waiting));
    EXPECT_TRUE(scene.IsOnFoot(scene.Driver)) << "one that was sat in is gone, not late";
}

TEST(Seat, OneWhoseGravityIsTurnedAboutUpLooksTheWayTheSeatFacesWhenTheySit)
{
    SeatScene scene;
    scene.ParkACar();
    const EntityId player = scene.Player(Vec3d(-3.0f, 0.0f, 0.0f));
    ASSERT_TRUE(SetGravityFrame(scene.Entities(), player, Quatf::FromAxisAngle(Vec3d::Up(), 1.1f), { "test" }));
    scene.Tick(2);
    ASSERT_TRUE(scene.Enter(player, scene.Driving).Accepted());
    scene.Tick();
    const Vec3d ahead =
        ComposeWorldTransform(scene.Reader(), scene.Driving).Rotation.RotateVector(Vec3d::Forward());
    EXPECT_LT((AimOf(scene.Reader(), player).Direction - ahead).Magnitude(), 1.0e-3f);
}
