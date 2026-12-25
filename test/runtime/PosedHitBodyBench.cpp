// What the whole of PosedHitBodySystem costs a tick for a crowd that moves.

#include "../support/BenchRecorder.h"
#include "PosedFigures.h"

#include <anim/AnimPoseSystem.h>

#include <gtest/gtest.h>

#include <format>
#include <string>
#include <string_view>
#include <typeinfo>
#include <vector>

using namespace PosedFigures;

namespace
{
constexpr int kCharacters = 256;
constexpr int kAcross = 16;
constexpr int kParts = 18;
constexpr int kJoints = 62; // as many as a detailed character has

// Two arms and two legs of joints on a spine, all moved by the clip that moves the chest.
SkeletonData ManyJoints()
{
    SkeletonData skeleton = FigureSkeleton();
    skeleton.Joints.resize(2);
    for (int joint = 2; joint < kJoints; ++joint)
    {
        SkeletonJoint made;
        made.Name = std::format("j{}", joint);
        made.ParentIndex = joint < 6 ? 1 : joint - 4;
        made.BindTranslation = Vec3d(joint % 2 == 0 ? 0.05f : -0.05f, joint % 4 < 2 ? 0.04f : -0.04f, 0.0f);
        made.BindRotation = Quatf::FromAxisAngle(Vec3d::Right(), 0.05f);
        skeleton.Joints.push_back(std::move(made));
    }
    return skeleton;
}

std::string ManyParts()
{
    std::string parts = R"({ "name": "chest", "bone": "chest", "region": "test.region.torso",
        "shapes": [ { "type": "capsule", "radius": 0.2, "half_height": 0.1 } ] })";
    for (int part = 1; part < kParts; ++part)
        parts += std::format(R"(, {{ "name": "p{0}", "bone": "j{1}", "hangs_from": "chest", "region": "test.region.head",
            "shapes": [ {{ "type": "capsule", "radius": 0.06, "half_height": 0.08 }} ] }})", part, part * 3);
    return std::format(R"({{ "skeleton": "{}", "parts": [ {} ] }})", kSkeleton, parts);
}

template <typename System>
double MillisecondsOf(const EngineSchedule& schedule)
{
    std::uint64_t total = 0;
    for (const ScheduleSystemTiming& timing : schedule.CollectTimings())
        if (std::string_view(timing.System) == typeid(System).name())
            total += timing.Nanoseconds;
    return static_cast<double>(total) * 1.0e-6;
}
} // namespace

TEST(PosedHitBodyBench, Generate)
{
    const char* path = std::getenv("SENCHA_POSED_HIT_BODY_BENCH_OUT");
    if (path == nullptr || path[0] == '\0')
        GTEST_SKIP() << "Set SENCHA_POSED_HIT_BODY_BENCH_OUT to record what the parts of posed characters cost a tick";
    Fixture scene(false, 0, ManyParts(), ManyJoints());
    std::vector<EntityId> crowd;
    for (int i = 0; i < kCharacters; ++i)
        crowd.push_back(scene.Figure(Vec3d(static_cast<float>(i % kAcross) * 3.0f, 0.0f, static_cast<float>(i / kAcross) * 3.0f)));

    const int ticks = Bench::RepsFromEnvironment("SENCHA_POSED_HIT_BODY_BENCH_REPS", 2000);
    constexpr int settle = 60;
    std::vector<double> parts;
    std::vector<double> poses;
    scene.Schedule.SetTimingEnabled(true);
    for (int tick = 0; tick < settle + ticks; ++tick)
    {
        for (std::size_t i = 0; i < crowd.size(); ++i)
            scene.Lunge(crowd[i], ((tick + static_cast<int>(i)) / 20) % 2 == 0);
        scene.Schedule.ResetTimings();
        scene.RunTicks(1);
        if (tick < settle)
            continue;
        parts.push_back(MillisecondsOf<PosedHitBodySystem>(scene.Schedule));
        poses.push_back(MillisecondsOf<AnimPoseSystem>(scene.Schedule));
    }
    EXPECT_EQ(scene.Simulation().BodyCount(), kCharacters * 2u);
    EXPECT_EQ(scene.Parts->Refused(), 0u);

    Bench::Recorder recorder;
    recorder.Record("posed_hit_bodies.256x18.system_median", "ms", Bench::Median(parts));
    recorder.Record("posed_hit_bodies.256x18.system_p95", "ms", Bench::Percentile(parts, 0.95));
    recorder.Record("posed_hit_bodies.256x18.poses_median", "ms", Bench::Median(poses));
    EXPECT_TRUE(recorder.WriteJson(path));
}
