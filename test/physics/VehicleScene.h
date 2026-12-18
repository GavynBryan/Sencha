#pragma once

#include "ContactScene.h"

#include <cmath>
#include <cstdint>
#include <iterator>
#include <numbers>

// A one and a half tonne car of four wheels, the rear two driven and on the handbrake, or the same
// chassis on two tracks of four wheels each, on a wide floor.
namespace VehicleScene
{
using namespace ContactScene;

inline constexpr EntityId kCar{ 7, 1 };
inline constexpr Vec3d kChassisHalf{ 0.9f, 0.3f, 2.0f };
// The chassis's height above what the car stands on, once it has settled.
inline constexpr float kRideHeight = 0.874f;

// Its top is at y = 0.
inline BodyDesc Plain(EntityId entity = kGround)
{
    BodyDesc desc = Solid(entity, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(500.0f, 0.5f, 500.0f)),
                          Vec3d(0.0f, -0.5f, 0.0f));
    desc.Friction = 1.0f;
    return desc;
}

inline BodyDesc Chassis(const Vec3d& position, EntityId entity = kCar)
{
    BodyDesc desc = Solid(entity, BodyMotion::Dynamic, CollisionShape::MakeBox(kChassisHalf), position);
    desc.Mass = 1500.0f;
    return desc;
}

inline constexpr float kWheelForward = 1.4f; // of the front wheels, and behind for the rear
inline constexpr float kWheelSide = 0.8f;
inline constexpr float kWheelMountHeight = -0.2f;

// Front left, front right, rear left, rear right.
inline WheeledVehicleDesc CarOn(PhysicsBodyId chassis)
{
    WheeledVehicleDesc desc;
    desc.Chassis = chassis;
    for (const float forward : { kWheelForward, -kWheelForward })
        for (const float side : { -kWheelSide, kWheelSide })
        {
            VehicleWheelDesc wheel;
            wheel.Mount.Position = Vec3d(side, kWheelMountHeight, 0.0f) + Vec3d::Forward() * forward;
            wheel.MaxSteer = forward > 0.0f ? 0.5f : 0.0f;
            wheel.MaxHandbrakeTorque = forward > 0.0f ? 0.0f : 4000.0f;
            desc.Wheels.push_back(wheel);
        }
    desc.Differentials.push_back({ .LeftWheel = 2, .RightWheel = 3 });
    return desc;
}

struct Car
{
    PhysicsBodyId Chassis{};
    PhysicsConstraintId Vehicle{};
};

inline Car AddCar(PhysicsWorld& world, const BodyDesc& chassis)
{
    Car car{ .Chassis = world.AddBody(chassis) };
    car.Vehicle = world.AddWheeledVehicle(CarOn(car.Chassis));
    return car;
}

inline Car AddCar(PhysicsWorld& world, const Vec3d& position = Vec3d(0.0f, kRideHeight, 0.0f))
{
    return AddCar(world, Chassis(position));
}

inline TrackedVehicleDesc TankOn(PhysicsBodyId chassis)
{
    TrackedVehicleDesc desc;
    desc.Chassis = chassis;
    for (const float forward : { 1.5f, 0.5f, -0.5f, -1.5f })
    {
        const Vec3d middle = Vec3d(0.0f, kWheelMountHeight, 0.0f) + Vec3d::Forward() * forward;
        desc.Left.Wheels.push_back({ .Position = middle + Vec3d::Left() * kWheelSide });
        desc.Right.Wheels.push_back({ .Position = middle + Vec3d::Right() * kWheelSide });
    }
    return desc;
}

inline Car AddTank(PhysicsWorld& world, const Vec3d& position = Vec3d(0.0f, kRideHeight, 0.0f))
{
    Car tank{ .Chassis = world.AddBody(Chassis(position)) };
    tank.Vehicle = world.AddTrackedVehicle(TankOn(tank.Chassis));
    return tank;
}

inline void Drive(PhysicsWorld& world, const Car& car, const VehicleControls& controls, int ticks)
{
    for (int tick = 0; tick < ticks; ++tick)
    {
        world.ApplyVehicleControls(car.Vehicle, controls);
        world.Step(kDt);
    }
}

// A drive that uses every control and both ways of going, over and over.
inline VehicleControls Course(int tick)
{
    static constexpr VehicleControls kLegs[] = {
        { .Throttle = 1.0f },
        { .Steering = 0.25f, .Throttle = 0.6f },
        { .Steering = -0.25f, .Throttle = 0.8f },
        { .Steering = 0.1f, .Brake = 0.5f },
        { .Throttle = 1.0f },
        { .Steering = -0.3f, .Throttle = 0.5f },
        { .Steering = 0.2f, .Handbrake = 0.5f },
        { .Throttle = -0.6f },
    };
    return kLegs[(tick / 45) % std::size(kLegs)];
}

inline Vec3d Place(const PhysicsWorld& world, const Car& car)
{
    return world.GetBodyTransform(car.Chassis).Position;
}

// Where the chassis's own direction points in the world.
inline Vec3d Pointing(const PhysicsWorld& world, const Car& car, const Vec3d& direction)
{
    return world.GetBodyTransform(car.Chassis).Rotation.RotateVector(direction);
}

inline int WheelsOn(const PhysicsWorld& world, const Car& car, PhysicsBodyId ground)
{
    const VehicleReading reading = world.ReadVehicle(car.Vehicle);
    int count = 0;
    for (std::size_t wheel = 0; wheel < reading.WheelCount; ++wheel)
        count += reading.Wheels[wheel].Ground == ground ? 1 : 0;
    return count;
}
} // namespace VehicleScene
