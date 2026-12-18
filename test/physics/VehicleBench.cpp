// What vehicles add to a step, and what their state costs to save and put back.

#include "../support/BenchRecorder.h"
#include "VehicleScene.h"

#include <physics/CollisionShapeCache.h>

#include <gtest/gtest.h>

#include <cstdlib>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace VehicleScene;

constexpr float kHalfFloor = 200.0f;
constexpr float kTile = 2.0f;
constexpr float kApart = 40.0f;

// A level's floor is a mesh: here two triangles to every two metres, rising and falling a little.
std::vector<Vec3d> UnevenFloor()
{
    const auto corner = [](int x, int z) {
        return Vec3d(static_cast<float>(x) * kTile, 0.05f * static_cast<float>((x * 7 + z * 13) % 3),
                     static_cast<float>(z) * kTile);
    };
    constexpr int kTiles = static_cast<int>(kHalfFloor / kTile);
    std::vector<Vec3d> triangles;
    for (int x = -kTiles; x < kTiles; ++x)
        for (int z = -kTiles; z < kTiles; ++z)
            for (const Vec3d& point : { corner(x, z), corner(x, z + 1), corner(x + 1, z), corner(x + 1, z),
                                        corner(x, z + 1), corner(x + 1, z + 1) })
                triangles.push_back(point);
    return triangles;
}

// At a steady 5 m/s in a circle, so that each stays by itself.
VehicleControls Circling(const PhysicsWorld& world, const Car& car)
{
    return { .Steering = 0.5f, .Throttle = world.ReadVehicle(car.Vehicle).ForwardSpeed < 5.0f ? 0.3f : 0.0f };
}

VehicleControls Parked(const PhysicsWorld&, const Car&)
{
    return { .Handbrake = 1.0f };
}

struct Yard
{
    CollisionShapeCache Shapes;
    PhysicsWorld World;
    PhysicsBodyId Floor{};
    std::vector<Car> Cars;

    using Add = Car (*)(PhysicsWorld&, const Vec3d&);

    Yard(Add add, int cars)
    {
        World.SetShapeCache(&Shapes);
        BodyDesc floor = Plain();
        floor.MeshShape = Shapes.BuildMesh(UnevenFloor()).Shape;
        floor.Position = Vec3d::Zero();
        Floor = World.AddBody(floor);
        for (int car = 0; car < cars; ++car)
            Cars.push_back(add(World, Vec3d(static_cast<float>(car % 5 - 2) * kApart, kRideHeight + 0.2f,
                                            static_cast<float>(car / 5 - 2) * kApart)));
    }

    std::vector<double> StepTimes(VehicleControls (*controls)(const PhysicsWorld&, const Car&), int reps)
    {
        std::vector<double> times;
        constexpr int kSettle = 300;
        for (int tick = 0; tick < kSettle + reps; ++tick)
        {
            const auto start = Bench::Clock::now();
            for (const Car& car : Cars)
                World.ApplyVehicleControls(car.Vehicle, controls(World, car));
            World.Step(kDt);
            if (tick >= kSettle)
                times.push_back(Bench::MillisecondsSince(start));
        }
        for (const Car& car : Cars)
        {
            EXPECT_EQ(World.IsBodyActive(car.Chassis), controls == &Circling);
            EXPECT_GT(WheelsOn(World, car, Floor), 2) << "none has rolled over or left the floor";
        }
        return times;
    }
};
} // namespace

TEST(VehicleBench, Generate)
{
    const char* path = std::getenv("SENCHA_VEHICLE_BENCH_OUT");
    if (path == nullptr || path[0] == '\0')
        GTEST_SKIP() << "Set SENCHA_VEHICLE_BENCH_OUT to record what vehicles cost a step";
    const int reps = Bench::RepsFromEnvironment("SENCHA_VEHICLE_BENCH_REPS", 3000);
    Bench::Recorder recorder;
    const std::pair<const char*, decltype(&Circling)> ways[] = { { "driving", &Circling }, { "parked", &Parked } };
    const std::pair<const char*, Yard::Add> kinds[] = { { "wheeled", &AddCar }, { "tracked", &AddTank } };
    for (const auto& [kind, add] : kinds)
        for (const auto& [way, controls] : ways)
            for (const int cars : { 0, 1, 20 })
            {
                std::vector<double> times = Yard(add, cars).StepTimes(controls, reps);
                const std::string name = std::format("vehicles.{}.{}.{}", kind, cars, way);
                recorder.Record(name + ".step_median", "ms", Bench::Median(times));
                recorder.Record(name + ".step_p95", "ms", Bench::Percentile(times, 0.95));
            }

    Yard one(&AddCar, 1);
    (void)one.StepTimes(&Circling, 1);
    constexpr int kCalls = 1000;
    const PhysicsConstraintId vehicle = one.Cars[0].Vehicle;
    SavedVehicleState state;
    const auto save = Bench::Clock::now();
    for (int call = 0; call < kCalls; ++call)
        state = one.World.SaveVehicleState(vehicle);
    recorder.Record("vehicles.save", "ms", Bench::MillisecondsSince(save) / kCalls);
    const auto restore = Bench::Clock::now();
    for (int call = 0; call < kCalls; ++call)
        EXPECT_TRUE(one.World.RestoreVehicleState(vehicle, state));
    recorder.Record("vehicles.restore", "ms", Bench::MillisecondsSince(restore) / kCalls);
    EXPECT_TRUE(recorder.WriteJson(path));
}
