// What keeping decals current, and finding what stands still for pictures of rooms, costs a frame of Kyusu's solid view
// on the CPU, in a level of many brushes. Records nothing unless SENCHA_LIVE_DECAL_BENCH_OUT names a file to write. The
// figures are in docs/renderer/decals.md and reflections.md.

#include "DecalViewFixture.h"

#include "../support/BenchRecorder.h"

#include <render/ShadowResidency.h>
#include <render/extract/ReflectionCapturePlanner.h>

#include <cstdio>
#include <cstdlib>
#include <format>
#include <string>
#include <vector>

namespace
{
constexpr int kAcross = 64;       // brushes a side: 4096 walls
constexpr float kPitch = 4.0f;    // metres
constexpr int kDecals = 200;
constexpr int kPanels = 200;

class LiveDecalBench : public DecalViewTest
{
protected:
    static Vec3d WallAt(int i) { return { kPitch * static_cast<float>(i % kAcross), 0, kPitch * static_cast<float>(i / kAcross) }; }

    void BuildLevel()
    {
        for (int i = 0; i < kAcross * kAcross; ++i)
            Walls.push_back(Document.GetScene().CreateBrush(WallAt(i), { 1.5f, 1.5f, 0.1f }));
        for (int i = 0; i < kPanels; ++i)
            Panel(Transform3f::Translation(WallAt(i * 20) + Vec3d(0, 0, 1)));
    }

    // Every other one on a wall and on a panel.
    void PlaceDecals()
    {
        for (int i = 0; i < kDecals; ++i)
            Decals.push_back(PlaceDecal(Transform3f::Translation(
                WallAt(i * 20) + (i % 2 == 0 ? Vec3d(0, 0, 0.1f) : Vec3d(0.3f, 0.3f, 1.0f)))));
    }

    // Moves `moved` a centimetre a frame.
    void Measure(Bench::Recorder& recorder, const std::string& name, const std::vector<EntityId>& moved)
    {
        const int frames = Bench::RepsFromEnvironment("SENCHA_LIVE_DECAL_BENCH_REPS", 240);
        std::vector<double> samples;
        std::vector<double> stillSamples;
        const std::size_t clips = View.ShownDecals().ClipCount();
        for (int frame = 0; frame < frames; ++frame)
        {
            for (const EntityId entity : moved)
            {
                Transform3f at = *Document.GetScene().TryGetLocalTransform(entity);
                at.Position.X += frame % 2 == 0 ? 0.01f : -0.01f;
                Document.GetScene().SetTransform(entity, at);
            }
            Document.GetScene().RefreshDerivedTransforms();
            const auto start = Bench::Clock::now();
            View.Build(Document);
            samples.push_back(Bench::MillisecondsSince(start));
            const auto stillStart = Bench::Clock::now();
            (void)View.StillOnes();
            stillSamples.push_back(Bench::MillisecondsSince(stillStart));
        }
        recorder.Record(name + ".median", "ms", Bench::Median(samples));
        recorder.Record(name + ".p99", "ms", Bench::Percentile(samples, 0.99));
        recorder.Record(name + ".still.median", "ms", Bench::Median(stillSamples));
        recorder.Record(name + ".clips_per_frame", "count",
                        static_cast<double>(View.ShownDecals().ClipCount() - clips) / static_cast<double>(frames));
    }

    void MeasureEach(Bench::Recorder& recorder, const std::string& level)
    {
        BuildView();
        Measure(recorder, level + ".idle", {});
        Measure(recorder, level + ".wall_without_decals", { Walls[1] });
        Measure(recorder, level + ".wall_with_one", { Walls[0] });
    }

    // What the pictures of `volumes` rooms spread over the level take of a frame in which nothing is edited.
    void MeasurePictures(Bench::Recorder& recorder, int volumes)
    {
        ReflectionCapturePlanner planner;
        ReflectionCaptureFrame captures;
        const ShadowResidency shadows;
        std::vector<double> samples;
        for (int frame = 0; frame < Bench::RepsFromEnvironment("SENCHA_LIVE_DECAL_BENCH_REPS", 240); ++frame)
        {
            Document.GetScene().RefreshDerivedTransforms();
            View.Build(Document);
            const auto start = Bench::Clock::now();
            const SceneRenderQueueBuilder::StillView still = View.StillOnes();
            std::vector<ReflectedPart> parts(still.Brushes.Parts().begin(), still.Brushes.Parts().end());
            parts.insert(parts.end(), still.Placed.Parts().begin(), still.Placed.Parts().end());
            planner.ClearVolumes();
            for (int i = 0; i < volumes; ++i)
                planner.AddVolume({ .Entity = { static_cast<EntityIndex>(i + 1), 1 } },
                                  WallAt(i * kAcross * kAcross / volumes), ReflectionVolumeComponent{});
            captures.BeginFrame();
            planner.Plan({ .Lights = {}, .Parts = parts, .Settings = View.Lights(), .Shadows = shadows,
                           .AddStill = [&](RenderViewFrame& face) {
                               still.Brushes.AppendInView(face.Camera, face.Queue);
                               still.Placed.AppendInView(face.Camera, face.Queue);
                           } },
                         { .FacesPerFrame = 1, .Seconds = 0.016f }, captures);
            samples.push_back(Bench::MillisecondsSince(start));
            captures.Schedule.ConfirmJobDone();
        }
        const std::string name = std::format("pictures.{}_volumes", volumes);
        recorder.Record(name + ".median", "ms", Bench::Median(samples));
        recorder.Record(name + ".p99", "ms", Bench::Percentile(samples, 0.99));
    }

    std::vector<EntityId> Walls;
    std::vector<EntityId> Decals;
};
}

TEST_F(LiveDecalBench, Generate)
{
    const char* out = std::getenv("SENCHA_LIVE_DECAL_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_LIVE_DECAL_BENCH_OUT to record the live decal bench";

    BuildLevel();
    World& world = Document.GetScene().GetRegistry().Components;
    for (const EntityId panel : Panels)
        world.TryGet<StaticMeshComponent>(panel)->Mesh = PanelMesh;
    Bench::Recorder recorder;
    Panels.clear();
    MeasureEach(recorder, "live_decals.none");
    PlaceDecals();
    MeasureEach(recorder, "live_decals.200");
    Measure(recorder, "live_decals.200.one_decal", { Decals[0] });
    Measure(recorder, "live_decals.200.every_decal", Decals);
    for (const int volumes : { 1, 8, 100 })
        MeasurePictures(recorder, volumes);
    for (const Bench::Metric& metric : recorder.Metrics())
        std::printf("%-48s %10.4f %s\n", metric.Name.c_str(), metric.Value, metric.Unit.c_str());
    ASSERT_TRUE(recorder.WriteJson(out));
    // The level's own handles again, for the asset stores to release.
    for (const EntityId entity : Document.GetScene().GetAllEntities())
        if (world.HasComponent<StaticMeshComponent>(entity))
            world.RemoveComponent<StaticMeshComponent>(entity);
}
