#include "BenchRecorder.h"

#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <gtest/gtest.h>

#include <cstdlib>
#include <format>

namespace
{
enum class Asked
{
    Nothing,
    Events,
    Predicate,
};

// What the crates stand on: the level's floor, that floor with a local collision set lying
// in it which none names, or that set.
enum class Footing
{
    Level,
    LevelBesideASet,
    Set,
};

constexpr std::uint32_t kStacks = 200;
constexpr std::uint32_t kLevels = 3;

// 600 awake crates in stacks of three on one floor. Sliding ones are collided afresh
// every step; still ones reuse the last step's contacts. The first `carries` are each held where
// they began by a driven pose, as a carry holds a body, and given their target outside the timing.
std::vector<double> StepTimes(bool sliding, Asked asked, Footing footing, int reps, std::uint32_t carries = 0)
{
    PhysicsWorld world;
    BodyDesc ground;
    ground.Shape = CollisionShape::MakeBox(Vec3d(200.0f, 0.5f, 200.0f));
    ground.Position = Vec3d(0.0f, -0.5f, 0.0f);
    ground.Layer = CollisionLayer::Static;
    (void)world.AddBody(ground);
    ground.Layer = CollisionLayer::LocalCollision;
    const PhysicsBodyId set = footing == Footing::Level ? PhysicsBodyId{} : world.AddBody(ground);
    std::vector<PhysicsBodyId> crates;
    std::vector<std::pair<PhysicsConstraintId, DrivenPoseTarget>> held;
    for (std::uint32_t i = 0; i < kStacks * kLevels; ++i)
    {
        const std::uint32_t stack = i / kLevels;
        BodyDesc crate;
        crate.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
        crate.Position = Vec3d(static_cast<float>(stack % 20) * 4.0f, 0.5f + static_cast<float>(i % kLevels),
                               static_cast<float>(stack / 20) * 4.0f);
        crate.Motion = BodyMotion::Dynamic;
        crate.UserData = PackEntity(EntityId{ i + 1, 1 });
        crate.ReportsContacts = asked == Asked::Events;
        crates.push_back(world.AddBody(crate));
        if (footing == Footing::Set)
            world.SetBodyStaticCollision(crates.back(), StaticCollisionSource{ .UsesLocalSet = true, .LocalSet = set });
        if (i < carries)
        {
            DrivenPoseConstraintDesc desc;
            desc.Follower = crates.back();
            desc.LinearDrive = { .Response = PoseDriveResponse::Spring, .FrequencyHz = 5.0f, .MaxForce = 1500.0f };
            desc.AngularDrive = { .Response = PoseDriveResponse::Spring, .FrequencyHz = 5.0f, .MaxTorque = 200.0f };
            held.emplace_back(world.AddDrivenPoseConstraint(desc),
                              DrivenPoseTarget{ .WorldFrame = { crate.Position, Quatf::Identity() } });
        }
    }
    if (asked == Asked::Predicate)
        world.SetContactPredicate([](const BodyContact& contact) { return contact.FirstEntity.Index != 100000; });

    std::vector<double> times;
    for (int tick = 0; tick < 120 + reps; ++tick)
    {
        for (const PhysicsBodyId crate : crates)
        {
            if (sliding)
                world.SetLinearVelocity(crate, Vec3d((tick / 30) % 2 == 0 ? 1.0f : -1.0f, 0.0f, 0.0f));
            world.WakeBody(crate);
        }
        for (const auto& [constraint, target] : held)
            world.SetDrivenPoseTarget(constraint, target);
        const auto start = Bench::Clock::now();
        world.Step(1.0f / 60.0f);
        if (tick >= 120)
            times.push_back(Bench::MillisecondsSince(start));
        if (asked == Asked::Events && tick >= 120)
        {
            EXPECT_GE(world.ContactEvents().size(), crates.size());
        }
    }
    EXPECT_EQ(world.GetCapacityFailures().OverflowedSteps, 0u);
    return times;
}
} // namespace

TEST(BodyContactBench, Generate)
{
    const char* path = std::getenv("SENCHA_CONTACT_BENCH_OUT");
    if (path == nullptr || path[0] == '\0')
        GTEST_SKIP() << "Set SENCHA_CONTACT_BENCH_OUT to record what the contact listener costs a step";
    const int reps = Bench::RepsFromEnvironment("SENCHA_CONTACT_BENCH_REPS", 1200);
    Bench::Recorder recorder;
    for (const bool sliding : { false, true })
    {
        const char* motion = sliding ? "sliding" : "still";
        for (const auto& [name, asked] : { std::pair{ "nothing", Asked::Nothing }, std::pair{ "events", Asked::Events },
                                           std::pair{ "predicate", Asked::Predicate } })
        {
            std::vector<double> times = StepTimes(sliding, asked, Footing::Level, reps);
            recorder.Record(std::format("contacts.{}.{}.step_median", motion, name), "ms", Bench::Median(times));
            recorder.Record(std::format("contacts.{}.{}.step_p95", motion, name), "ms", Bench::Percentile(times, 0.95));
        }
        for (const auto& [name, footing] : { std::pair{ "level", Footing::Level },
                                             std::pair{ "level_beside_a_set", Footing::LevelBesideASet },
                                             std::pair{ "set", Footing::Set } })
        {
            std::vector<double> times = StepTimes(sliding, Asked::Nothing, footing, reps);
            recorder.Record(std::format("footing.{}.{}.step_median", motion, name), "ms", Bench::Median(times));
        }
    }
    for (const bool sliding : { false, true })
    {
        for (const std::uint32_t carries : { 0u, 16u })
        {
            std::vector<double> times = StepTimes(sliding, Asked::Nothing, Footing::Level, reps, carries);
            const char* motion = sliding ? "sliding" : "still";
            recorder.Record(std::format("carries.{}.{}.step_median", carries, motion), "ms", Bench::Median(times));
            recorder.Record(std::format("carries.{}.{}.step_p95", carries, motion), "ms", Bench::Percentile(times, 0.95));
        }
    }
    EXPECT_TRUE(recorder.WriteJson(path));
}
