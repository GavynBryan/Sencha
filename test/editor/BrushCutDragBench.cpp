// What a frame of dragging a Subtract cutter costs the viewport on the CPU: the
// transform refresh, finding what the cutter reaches, the cut, and the draw
// set's re-bake up to the mesh it would hand the GPU. Records nothing unless
// SENCHA_BRUSH_CUT_DRAG_BENCH_OUT names a file to write.
// (docs/plans/brush-subtract-and-cook-cleanup.md, section 9, Slice 1)

#include "BenchRecorder.h"
#include "WorkspaceFixture.h"

#include "brush/BrushOps.h"
#include "render/BrushDrawSet.h"

#include <assets/static_mesh/MeshGeometry.h>

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace
{
constexpr int kRooms = 20;
constexpr int kBrushesPerRoom = 25;
constexpr float kRoomPitch = 12.0f;

class BrushCutDragBench : public WorkspaceTest
{
protected:
    BrushCutDragBench()
        : Bakes(BrushBakeCache::Gpu{
              .Bake = [this](const MeshGeometry&) { return StaticMeshHandle{ NextMesh++, 1 }; },
              .Destroy = [](StaticMeshHandle) {},
              .Lease = [](const AssetRef&) { return MaterialHandle{ 1, 1 }; },
              .Release = [](MaterialHandle) {},
          })
    {
    }

    // A row of 10 x 10 x 3 rooms: floor, ceiling, four walls, and crates on the
    // floor to 25 brushes; one doorway cutter in each room's south wall.
    void BuildLevel()
    {
        for (int r = 0; r < kRooms; ++r)
        {
            const float x = kRoomPitch * static_cast<float>(r);
            (void)Scene().CreateBrush({ x, -0.25f, 0 }, { 5, 0.25f, 5 });
            (void)Scene().CreateBrush({ x, 3.25f, 0 }, { 5, 0.25f, 5 });
            (void)Scene().CreateBrush({ x, 1.5f, -4.875f }, { 5, 1.5f, 0.125f });
            (void)Scene().CreateBrush({ x, 1.5f, 4.875f }, { 5, 1.5f, 0.125f });
            (void)Scene().CreateBrush({ x - 4.875f, 1.5f, 0 }, { 0.125f, 1.5f, 4.75f });
            (void)Scene().CreateBrush({ x + 4.875f, 1.5f, 0 }, { 0.125f, 1.5f, 4.75f });
            for (int crate = 6; crate < kBrushesPerRoom; ++crate)
                (void)Scene().CreateBrush({ x - 3.5f + 1.5f * static_cast<float>(crate % 5), 0.4f,
                                            -2.5f + 1.5f * static_cast<float>(crate / 5) },
                                          { 0.4f, 0.4f, 0.4f });
            BrushModifier subtract;
            subtract.Params = SubtractModifier{};
            Cutters.push_back(Scene().CreateBrushFromMesh(Transform3f::Translation({ x, 1.0f, -4.875f }),
                                                          BrushOps::MakeBox({ 0.5f, 1.0f, 0.5f }), { subtract }));
        }
    }

    // Two rooms of air away from the row, and an Inner cutter pushed into both.
    void BuildPassage()
    {
        const auto inner = [&](Vec3d at, Vec3d half, BrushModifierStack stack) {
            return Scene().CreateBrushFromMesh(Transform3f::Translation(at), BrushOps::FlipAllFaces(BrushOps::MakeBox(half)),
                                               std::move(stack));
        };
        (void)inner({ 0, 1.5f, 40 }, { 4, 1.5f, 4 }, {});
        (void)inner({ 12, 1.5f, 40 }, { 4, 1.5f, 4 }, {});
        BrushModifier subtract;
        subtract.Params = SubtractModifier{};
        Passage = inner({ 6, 1, 40 }, { 3, 1, 0.5f }, { subtract });
    }

    bool Frame()
    {
        Scene().RefreshDerivedTransforms();
        return Draws.Refresh(Scene(), Bakes, Default);
    }

    void Drag(Bench::Recorder& recorder, const std::string& name, std::vector<EntityId> moved, Vec3d from, Vec3d step)
    {
        const int frames = Bench::RepsFromEnvironment("SENCHA_BRUSH_CUT_DRAG_BENCH_REPS", 240);
        const std::vector<Vec3d> rest = [&] {
            std::vector<Vec3d> at;
            for (const EntityId entity : moved)
                at.push_back(Scene().TryGetLocalTransform(entity)->Position);
            return at;
        }();
        std::vector<double> samples;
        const std::size_t before = Draws.EntityRebuildCount();
        for (int frame = 0; frame < frames; ++frame)
        {
            const auto start = Bench::Clock::now();
            for (std::size_t i = 0; i < moved.size(); ++i)
                Scene().SetTransform(moved[i], Transform3f::Translation(rest[i] + from + step * static_cast<float>(frame)));
            const bool changed = Frame();
            samples.push_back(Bench::MillisecondsSince(start));
            EXPECT_EQ(changed, !moved.empty()) << name << " frame " << frame;
        }
        recorder.Record(name + ".median", "ms", Bench::Median(samples));
        recorder.Record(name + ".p99", "ms", Bench::Percentile(samples, 0.99));
        recorder.Record(name + ".brushes_rebuilt_per_frame", "count",
                        static_cast<double>(Draws.EntityRebuildCount() - before) / static_cast<double>(frames));
        for (std::size_t i = 0; i < moved.size(); ++i)
            Scene().SetTransform(moved[i], Transform3f::Translation(rest[i]));
        (void)Frame();
    }

    const AssetRef Default{ AssetType::Material, "asset://materials/dev/gray.smat" };
    std::uint32_t NextMesh = 1;
    std::vector<EntityId> Cutters;
    EntityId Passage;
    BrushDrawSet Draws;
    BrushBakeCache Bakes;
};
} // namespace

TEST_F(BrushCutDragBench, Generate)
{
    const char* out = std::getenv("SENCHA_BRUSH_CUT_DRAG_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_BRUSH_CUT_DRAG_BENCH_OUT to record the cutter drag bench";

    BuildLevel();
    BuildPassage();
    ASSERT_TRUE(Frame());
    Bench::Recorder recorder;
    const Vec3d along{ 0.01f, 0, 0 };
    Drag(recorder, "cut_drag.idle", {}, {}, {});
    Drag(recorder, "cut_drag.doorway", { Cutters[7] }, { -1.2f, 0, 0 }, along);
    // Into the room's corner: both walls and the floor.
    Drag(recorder, "cut_drag.corner", { Cutters[7] }, { -5.2f, -0.2f, 0.2f }, { 0.002f, 0, 0 });
    Drag(recorder, "cut_drag.all_twenty", Cutters, { -1.2f, 0, 0 }, along);
    const Vec3d across{ 0, 0, 0.01f };
    Drag(recorder, "cut_drag.passage_level", { Passage }, { 0, 0, -1.2f }, across);
    Drag(recorder, "cut_drag.passage_raised", { Passage }, { 0, 0.3f, -1.2f }, across);
    for (const Bench::Metric& metric : recorder.Metrics())
        printf("%-48s %10.4f %s\n", metric.Name.c_str(), metric.Value, metric.Unit.c_str());
    ASSERT_TRUE(recorder.WriteJson(out));
}
