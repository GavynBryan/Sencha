// What limbs cost a tick for a crowd that walks: two feet and a head each, against the same crowd without them.

#include "../support/BenchRecorder.h"
#include "LimbFigures.h"

#include <anatomy/LimbAims.h>
#include <anim/AnimClock.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>
#include <typeinfo>
#include <vector>

using namespace LimbFigures;

namespace
{
constexpr int kCharacters = 256;
constexpr int kAcross = 16;
constexpr std::string_view kFeetAndHead = R"([
    { "name": "leg_l", "tip": "foot_l", "does": "plants" }, { "name": "leg_r", "tip": "foot_r", "does": "plants" },
    { "name": "head", "tip": "head", "from": "chest", "does": "looks" } ])";

struct Crowd
{
    double System = 0.0; // milliseconds a tick
    double Rays = 0.0;
};

template <typename System>
double MillisecondsOf(const EngineSchedule& schedule)
{
    std::uint64_t total = 0;
    for (const ScheduleSystemTiming& timing : schedule.CollectTimings())
        if (std::string_view(timing.System) == typeid(System).name())
            total += timing.Nanoseconds;
    return static_cast<double>(total) * 1.0e-6;
}

// The owner thread's share, taken again by itself.
double AimingMilliseconds(Walkers& scene, const std::vector<EntityId>& crowd)
{
    std::optional<PosedAnatomies> posed = PosedAnatomies::In(scene.Entities);
    LimbConditions conditions;
    const LimbAimSources sources{ .Entities = scene.Entities, .Posed = *posed, .Conditions = conditions,
                                  .Physics = &scene.Simulation(), .Openings = nullptr, .Log = nullptr,
                                  .Clock = AnimClock::Uniform(scene.Now), .TickSeconds = Walkers::kTick };
    const auto start = std::chrono::steady_clock::now();
    for (const EntityId entity : crowd)
        if (const std::optional<PosedAnatomy> figure = posed->Of(entity, scene.Rig))
        {
            LimbPoseInput input{ .Anatomy = figure->Anatomy, .Skeleton = figure->Skeleton,
                                 .Pose = figure->Slot->Simulated.Current };
            AimLimbs(sources, entity, *figure, input);
        }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

Crowd Measure(std::string_view limbs, std::uint32_t workers, int ticks)
{
    Walkers scene(workers, WalkerAnatomy(limbs));
    (void)scene.Ground();
    for (int step = 0; step < 24; ++step)
        (void)scene.Block(Vec3d(0.0f, 0.1f, static_cast<float>(step) * 2.0f), Vec3d(30.0f, 0.1f, 0.5f));
    std::vector<EntityId> crowd;
    for (int i = 0; i < kCharacters; ++i)
        crowd.push_back(scene.Walker());
    scene.RunTicks(2);
    const EntityId watched = scene.Place(Vec3d(3.0f, 2.0f, -10.0f));
    for (std::size_t i = 0; i < crowd.size() && limbs != "[]"; ++i)
        EXPECT_TRUE(scene.Goals().Look(Walkers::By(i + 1), crowd[i], watched).Answer().Accepted());

    std::vector<double> system;
    std::vector<double> rays;
    scene.Schedule.SetTimingEnabled(true);
    for (int tick = 0; tick < ticks + kAcross; ++tick)
    {
        for (int i = 0; i < kCharacters; ++i)
            scene.Put(crowd[static_cast<std::size_t>(i)],
                      Vec3d(static_cast<float>(i % kAcross) - 8.0f, 0.0f, static_cast<float>(i / kAcross) + static_cast<float>(tick % 60) * 0.03f));
        scene.Schedule.ResetTimings();
        scene.RunTicks(1);
        if (tick < kAcross)
            continue;
        system.push_back(MillisecondsOf<PoseGoalSystem>(scene.Schedule));
        if (tick % 8 == 0)
            rays.push_back(AimingMilliseconds(scene, crowd));
    }
    return { .System = Bench::Median(system), .Rays = Bench::Median(rays) };
}
} // namespace

TEST(PoseGoalBench, Generate)
{
    const char* path = std::getenv("SENCHA_POSE_GOAL_BENCH_OUT");
    if (path == nullptr || path[0] == '\0')
        GTEST_SKIP() << "Set SENCHA_POSE_GOAL_BENCH_OUT to record what the limbs of posed characters cost a tick";
    const int ticks = Bench::RepsFromEnvironment("SENCHA_POSE_GOAL_BENCH_REPS", 1000);
    Bench::Recorder recorder;
    recorder.Record("pose_goals.256.no_limbs.serial", "ms", Measure("[]", 0, ticks).System);
    for (const std::uint32_t workers : { 0u, 4u })
    {
        const Crowd crowd = Measure(kFeetAndHead, workers, ticks);
        recorder.Record(std::format("pose_goals.256.feet_and_head.{}_workers", workers), "ms", crowd.System);
        recorder.Record(std::format("pose_goals.256.feet_and_head.{}_workers.aiming", workers), "ms", crowd.Rays);
    }
    EXPECT_TRUE(recorder.WriteJson(path));
}
