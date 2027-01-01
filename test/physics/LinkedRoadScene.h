#pragma once

#include "LinkCrossingHost.h"
#include "LinkedScene.h"
#include "SeatScene.h"

#include <app/LinkTraversalSystem.h>
#include <physics/BodiesAtApertures.h>
#include <seat/SeatsThroughLinks.h>
#include <zone/CrossesZones.h>

#include <functional>

// A car that drives at a doorway with two people in it, one well ahead of its middle and one well behind.
namespace LinkedRoadScene
{
using namespace LinkCrossingTest;

inline constexpr float kHalfOpening = 1.5f;
inline constexpr Vec3d kEntry(0.0f, kHalfOpening, -10.0f);
inline constexpr Vec3d kExit(100.0f, kHalfOpening, 0.0f);
// Well ahead of the middle of the car, and well behind it.
inline constexpr Vec3d kAhead(-0.4f, 0.5f, -1.2f);
inline constexpr Vec3d kBehind(0.4f, 0.5f, 1.2f);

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
} // namespace LinkedRoadScene
