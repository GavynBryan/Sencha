// What looking after the bodies near a link, and what they touch through it, adds to a physics step.

#include "../support/BenchRecorder.h"
#include "LinkedRooms.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <format>
#include <string>
#include <vector>

namespace
{
using namespace LinkCrossingTest;

struct Cost
{
    std::vector<double> Step;
    std::vector<double> AtApertures;
};

// `crates` in rows before the room's door, close enough to be given its opening. Nothing touches.
Cost CostOf(int crates, bool turning, int reps)
{
    constexpr int kAcross = 5;
    constexpr float kApart = 0.5f;
    LinkedRooms rooms(far_places::Facings().front(), Vec3d::Zero(), far_places::HallDoorBeside(Vec3d::Zero()));
    for (int crate = 0; crate < crates; ++crate)
    {
        RigidBody body;
        body.Motion = BodyMotion::Dynamic;
        body.GravityScale = 0.0f;
        body.AngularDamping = 0.0f;
        body.AngularVelocity = turning ? Vec3d(0.0f, 1.0f, 0.0f) : Vec3d::Zero();
        const Vec3d at(static_cast<float>(crate % kAcross - kAcross / 2) * kApart,
                       static_cast<float>(crate / kAcross - 2) * kApart, -0.4f);
        (void)rooms.Body(CollisionShape::MakeBox(Vec3d(0.1f, 0.1f, 0.1f)),
                         { rooms.InTheRoom(at), rooms.Faces.RoomRotation, Vec3d::One() }, body, kRoom);
    }
    World& world = rooms.Runtime.Entities();
    Cost cost;
    constexpr int kSettle = 120;
    for (int tick = 0; tick < kSettle + reps; ++tick)
    {
        rooms.Bodies.SyncToPhysics(world, rooms.Partitions, kDt);
        (void)rooms.Sets.BuildPending();
        const auto before = Bench::Clock::now();
        rooms.AtApertures.BeforeStep(world, kDt);
        double spent = Bench::MillisecondsSince(before);
        const auto step = Bench::Clock::now();
        rooms.Physics.Step(kDt);
        const double stepped = Bench::MillisecondsSince(step);
        rooms.Bodies.SyncFromPhysics(world, rooms.Partitions);
        const auto after = Bench::Clock::now();
        rooms.AtApertures.AfterStep();
        rooms.Traversal.CrossBodies();
        spent += Bench::MillisecondsSince(after);
        if (tick < kSettle)
            continue;
        cost.Step.push_back(stepped);
        cost.AtApertures.push_back(spent);
    }
    EXPECT_EQ(rooms.AtApertures.Sweeps().size(), static_cast<std::size_t>(crates));
    EXPECT_EQ(rooms.Traversal.BodyStats().Crossed, 0u);
    return cost;
}

// The step of `pairs` crates that reach through a door, each with a crate of its own in the hall that it touches
// or stands well clear of. Each step starts the same, with the two of a pair pressed together.
std::vector<double> StepWithPairs(int pairs, bool touching, int reps)
{
    constexpr int kAcross = 5;
    constexpr float kApart = 0.5f;
    constexpr float kHalf = 0.1f;
    constexpr float kReach = 0.05f;
    constexpr float kClear = 0.8f;
    LinkedRooms rooms(far_places::Facings().front(), Vec3d::Zero(), far_places::HallDoorBeside(Vec3d::Zero()));
    RigidBody body;
    body.Motion = BodyMotion::Dynamic;
    body.GravityScale = 0.0f;
    struct Placed
    {
        EntityId Crate;
        Vec3d At;
        Quatf Facing;
    };
    std::vector<Placed> crates;
    const auto place = [&](const Vec3d& at, const Quatf& facing, ZoneId zone) {
        const CollisionShape crate = CollisionShape::MakeBox(Vec3d(kHalf, kHalf, kHalf));
        crates.push_back({ rooms.Body(crate, { at, facing, Vec3d::One() }, body, zone), at, facing });
    };
    for (int pair = 0; pair < pairs; ++pair)
    {
        const float across = static_cast<float>(pair % kAcross - kAcross / 2) * kApart;
        const float up = static_cast<float>(pair / kAcross - 2) * kApart;
        place(rooms.InTheRoom(Vec3d(across, up, kReach - kHalf)), rooms.Faces.RoomRotation, kRoom);
        place(rooms.InTheHall(Vec3d(-across, up, -kReach - kHalf - (touching ? 0.0f : kClear))),
              rooms.Faces.HallRotation, kHall);
    }
    World& world = rooms.Runtime.Entities();
    std::vector<double> steps;
    constexpr int kSettle = 120;
    for (int tick = 0; tick < kSettle + reps; ++tick)
    {
        rooms.Bodies.SyncToPhysics(world, rooms.Partitions, kDt);
        (void)rooms.Sets.BuildPending();
        for (const Placed& placed : crates)
        {
            const PhysicsBodyId crate = rooms.BodyOf(placed.Crate);
            rooms.Physics.SetBodyTransform(crate, placed.At, placed.Facing);
            rooms.Physics.SetLinearVelocity(crate, placed.Facing.RotateVector(Vec3d(0.0f, 0.0f, 0.1f)));
            rooms.Physics.SetAngularVelocity(crate, Vec3d::Zero());
        }
        rooms.AtApertures.BeforeStep(world, kDt);
        const auto before = Bench::Clock::now();
        rooms.Physics.Step(kDt);
        const double stepped = Bench::MillisecondsSince(before);
        rooms.Bodies.SyncFromPhysics(world, rooms.Partitions);
        rooms.AtApertures.AfterStep();
        rooms.Traversal.CrossBodies();
        if (tick >= kSettle)
            steps.push_back(stepped);
    }
    EXPECT_EQ(rooms.Physics.LinkContactCount(), touching ? static_cast<std::uint32_t>(pairs) : 0u);
    EXPECT_EQ(rooms.Traversal.BodyStats().Crossed, 0u);
    return steps;
}
} // namespace

TEST(BodyCrossingBench, Generate)
{
    const char* path = std::getenv("SENCHA_BODY_CROSSING_BENCH_OUT");
    if (path == nullptr || path[0] == '\0')
        GTEST_SKIP() << "Set SENCHA_BODY_CROSSING_BENCH_OUT to record what bodies near a link cost a step";
    const int reps = Bench::RepsFromEnvironment("SENCHA_BODY_CROSSING_BENCH_REPS", 3000);
    Bench::Recorder recorder;
    for (const int crates : { 0, 1, 20 })
        for (const bool turning : { false, true })
        {
            Cost cost = CostOf(crates, turning, reps);
            const std::string name = std::format("bodies_at_links.{}.{}", crates, turning ? "turning" : "still");
            recorder.Record(name + ".step_median", "ms", Bench::Median(cost.Step));
            recorder.Record(name + ".at_apertures_median", "ms", Bench::Median(cost.AtApertures));
            recorder.Record(name + ".at_apertures_p95", "ms", Bench::Percentile(cost.AtApertures, 0.95));
        }
    for (const int pairs : { 0, 1, 20 })
        for (const bool touching : { false, true })
        {
            std::vector<double> steps = StepWithPairs(pairs, touching, reps);
            const std::string name = std::format("pairs_through_a_link.{}.{}", pairs, touching ? "touching" : "clear");
            recorder.Record(name + ".step_median", "ms", Bench::Median(steps));
            recorder.Record(name + ".step_p95", "ms", Bench::Percentile(steps, 0.95));
        }
    EXPECT_TRUE(recorder.WriteJson(path));
}
