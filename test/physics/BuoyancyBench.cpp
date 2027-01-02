// What fluid costs a tick for the bodies in it.

#include "../support/BenchRecorder.h"
#include "AuthoredJointScene.h"

#include <physics/FluidBuoyancy.h>
#include <physics/SensorOverlapSystem.h>
#include <physics/components/FluidVolume.h>

#include <gtest/gtest.h>

#include <cstdlib>
#include <format>
#include <vector>

namespace
{
// Crates that turn where they hang, so that none falls asleep and none moves off.
class PoolOfCrates : public AuthoredJointScene
{
public:
    explicit PoolOfCrates(int crates)
    {
        constexpr int kAcross = 20;
        const EntityId pool = Place(At(Vec3d::Zero()));
        Entities().AddComponent<Collider>(
            pool, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(40.0f, 4.0f, 40.0f)), .IsTrigger = true });
        Entities().AddComponent<FluidVolume>(pool, { .LinearDrag = 0.0f, .AngularDrag = 0.0f });
        for (int crate = 0; crate < crates; ++crate)
        {
            const EntityId made = Crate(Vec3d(static_cast<float>(crate % kAcross - kAcross / 2) * 2.0f, 0.0f,
                                              static_cast<float>(crate / kAcross - 5) * 2.0f));
            RigidBody& body = *Entities().TryGet<RigidBody>(made);
            body.GravityScale = 0.0f;
            body.AngularVelocity = Vec3d(0.0f, 1.0f, 0.0f);
        }
    }

    std::vector<double> CostOfFluid(int reps)
    {
        constexpr int kSettle = 30;
        Tick(kSettle);
        FluidBuoyancy buoyancy(Simulation());
        std::vector<double> spent;
        for (int rep = 0; rep < reps; ++rep)
        {
            const auto before = Bench::Clock::now();
            buoyancy.Apply(Entities(), Active, kDt);
            spent.push_back(Bench::MillisecondsSince(before));
            Tick();
        }
        return spent;
    }

private:
    void AfterStep(PhysicsContext& context) override { Sensors.Physics(context); }

    SensorOverlapSystem Sensors{ Step };
};
} // namespace

TEST(BuoyancyBench, Generate)
{
    const char* path = std::getenv("SENCHA_BUOYANCY_BENCH_OUT");
    if (path == nullptr || path[0] == '\0')
        GTEST_SKIP() << "Set SENCHA_BUOYANCY_BENCH_OUT to record what fluid costs for the bodies in it";
    const int reps = Bench::RepsFromEnvironment("SENCHA_BUOYANCY_BENCH_REPS", 3000);
    Bench::Recorder recorder;
    for (const int crates : { 1, 20, 200 })
    {
        PoolOfCrates pool(crates);
        std::vector<double> spent = pool.CostOfFluid(reps);
        recorder.Record(std::format("bodies_in_fluid.{}.median", crates), "ms", Bench::Median(spent));
        recorder.Record(std::format("bodies_in_fluid.{}.p95", crates), "ms", Bench::Percentile(spent, 0.95));
    }
    EXPECT_TRUE(recorder.WriteJson(path));
}
