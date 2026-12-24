// What posing bodies made of parts every tick costs, and the shots through them.

#include "../support/BenchRecorder.h"
#include "ContactScene.h"

#include <physics/BodyParts.h>
#include <physics/PhysicsQueries.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <vector>

namespace
{
constexpr int kBodies = 256;
constexpr int kAcross = 16;
constexpr float kApart = 2.0f;
constexpr std::size_t kParts = 18;

struct Cost
{
    std::vector<double> Moves;
    std::vector<double> Rays;
    std::vector<double> Step;
    int Struck = 0;
};

// Two columns of nine capsules, each turned a little by its place in the column and by the tick.
void Pose(int body, int tick, std::vector<Transform3f>& places)
{
    for (std::size_t part = 0; part < kParts; ++part)
    {
        const float side = part % 2 == 0 ? -0.15f : 0.15f;
        const float swing = 0.4f * std::sin(static_cast<float>(tick) * 0.1f + static_cast<float>(body + static_cast<int>(part)));
        places[part] = { Vec3d(side, 0.15f + 0.2f * static_cast<float>(part / 2), 0.1f * swing),
                         Quatf::FromAxisAngle(Vec3d::Right(), swing), Vec3d::One() };
    }
}

Vec3d PlaceOf(int body, int tick)
{
    return { static_cast<float>(body % kAcross) * kApart + 0.3f * std::sin(static_cast<float>(tick) * 0.05f), 0.0f,
             static_cast<float>(body / kAcross) * kApart };
}

Cost CostOf(int reps)
{
    PhysicsWorld world;
    (void)world.AddBody(ContactScene::Ground());
    std::vector<Transform3f> places(kParts);
    Pose(0, 0, places);
    std::vector<BodyPart> parts;
    for (const Transform3f& place : places)
        parts.push_back({ .Shape = CollisionShape::MakeCapsule(0.07f, 0.08f), .Place = place,
                          .Region = GameplayTagId{ static_cast<std::uint32_t>(parts.size() % 4 + 1) } });
    std::vector<PhysicsBodyId> bodies;
    for (int body = 0; body < kBodies; ++body)
        bodies.push_back(world.AddBodyOfParts({ .Parts = parts, .Position = PlaceOf(body, 0),
                                                .UserData = PackEntity({ static_cast<std::uint32_t>(body + 10), 1 }) }));
    std::vector<Transform3f> posed(kParts * kBodies);
    Cost cost;
    constexpr int kSettle = 60;
    for (int tick = 0; tick < kSettle + reps; ++tick)
    {
        for (int body = 0; body < kBodies; ++body)
        {
            Pose(body, tick, places);
            std::ranges::copy(places, posed.begin() + static_cast<std::ptrdiff_t>(kParts) * body);
        }
        const auto moving = Bench::Clock::now();
        for (int body = 0; body < kBodies; ++body)
            world.PlaceBodyOfParts(bodies[static_cast<std::size_t>(body)], PlaceOf(body, tick), Quatf::Identity(),
                                   std::span(posed).subspan(kParts * static_cast<std::size_t>(body), kParts));
        const double moved = Bench::MillisecondsSince(moving);

        // At each body from in front of them all, so a ray passes as many as stand before it.
        const PhysicsQueries queries(world);
        const auto firing = Bench::Clock::now();
        int struck = 0;
        for (int body = 0; body < kBodies; ++body)
        {
            const Vec3d from(PlaceOf(body, tick).X, 1.0f, -5.0f);
            const Vec3d to = PlaceOf(body, tick) + Vec3d(0.15f, 1.1f, 0.0f);
            const RaycastHit hit = queries.Raycast(from, (to - from).Normalized(), 60.0f, { .Collision = kShotQuery });
            struck += hit.Region.IsValid() ? 1 : 0;
        }
        const double fired = Bench::MillisecondsSince(firing);

        const auto stepping = Bench::Clock::now();
        world.Step(ContactScene::kDt);
        const double stepped = Bench::MillisecondsSince(stepping);
        if (tick < kSettle)
            continue;
        cost.Moves.push_back(moved);
        cost.Rays.push_back(fired);
        cost.Step.push_back(stepped);
        cost.Struck += struck;
    }
    return cost;
}
} // namespace

TEST(BodyOfPartsBench, Generate)
{
    const char* path = std::getenv("SENCHA_BODY_OF_PARTS_BENCH_OUT");
    if (path == nullptr || path[0] == '\0')
        GTEST_SKIP() << "Set SENCHA_BODY_OF_PARTS_BENCH_OUT to record what posing bodies made of parts costs a tick";
    const int reps = Bench::RepsFromEnvironment("SENCHA_BODY_OF_PARTS_BENCH_REPS", 3000);
    Cost cost = CostOf(reps);
    EXPECT_GT(cost.Struck, reps * kBodies / 2) << "rays that strike no one measure nothing";
    Bench::Recorder recorder;
    recorder.Record("bodies_of_parts.256x18.moves_median", "ms", Bench::Median(cost.Moves));
    recorder.Record("bodies_of_parts.256x18.moves_p95", "ms", Bench::Percentile(cost.Moves, 0.95));
    recorder.Record("bodies_of_parts.256x18.rays_256_median", "ms", Bench::Median(cost.Rays));
    recorder.Record("bodies_of_parts.256x18.step_median", "ms", Bench::Median(cost.Step));
    EXPECT_TRUE(recorder.WriteJson(path));
}
