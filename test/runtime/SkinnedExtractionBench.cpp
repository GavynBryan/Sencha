// Records what extracting a crowd of posed characters costs the owner thread, by how many
// of them stand in view, and what bounding a mesh's joints costs as it loads.
// Env-gated: SENCHA_SKINNED_EXTRACTION_BENCH_OUT names the file.

#include "BenchRecorder.h"
#include "LinkedViewTestScene.h"
#include "PosedCharacterScene.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <format>

namespace
{
constexpr std::uint32_t kJoints = 62;
constexpr std::size_t kCharacters = 256;

SkinnedBody BranchingBody()
{
    SkinnedBody body;
    for (std::uint32_t j = 0; j < kJoints; ++j)
        body.AddJoint(static_cast<int>(j + 1) / 2 - 1,
                      j == 0 ? Vec3d(0.0f, 1.0f, 0.0f) : Vec3d(j % 2 == 0 ? 0.1f : -0.1f, 0.12f, 0.0f));
    std::vector<Mat4> bind;
    BuildBindModelTransforms(body.Skeleton, bind);
    for (std::uint32_t j = 0; j < kJoints; ++j)
        for (const float side : { -0.08f, 0.08f })
            body.AddVertex(bind[j].TransformPoint(Vec3d(side, side, side)),
                           { .Joints = { static_cast<std::uint16_t>(j) }, .Weights = { 255 } });
    return body;
}

// `inView` characters stand in rows before the eye and the rest behind it.
void Crowd(PosedCharacterScene& scene, std::size_t inView)
{
    std::vector<Transform3f> previous = BranchingBody().BindPose();
    std::vector<Transform3f> current = previous;
    for (std::uint32_t j = 0; j < kJoints; ++j)
    {
        previous[j].Rotation = Quatf::FromAxisAngle(Vec3d::Up(), 0.3f);
        current[j].Rotation = Quatf::FromAxisAngle(Vec3d::Right(), 0.4f);
    }
    for (std::size_t i = 0; i < kCharacters; ++i)
    {
        const float row = 10.0f + static_cast<float>(i / 16) * 2.0f;
        (void)scene.Character(Vec3d((static_cast<float>(i % 16) - 7.5f) * 1.2f, 0.0f, i < inView ? -row : row),
                              previous, current);
    }
}

// Median milliseconds one extraction takes, each frame at another share of the tick.
void Measure(Bench::Recorder& recorder, std::size_t inView)
{
    PosedCharacterScene scene(BranchingBody());
    Crowd(scene, inView);
    const CameraRenderData eye = LinkedViewTestScene::Eye(Vec3d(0.0f, 1.5f, 0.0f), 0.0f);
    RenderQueue queue;
    SkinnedPoseFrameData poses;
    std::vector<double> samples;
    for (int frame = 0; frame < 1000; ++frame)
    {
        queue.Reset();
        poses.Reset();
        const auto start = Bench::Clock::now();
        scene.Extraction.Extract(scene.Entities, scene.Zone, scene.Caches, eye, queue,
                                 static_cast<double>(frame % 7) / 7.0, &poses);
        if (frame >= 100)
            samples.push_back(Bench::MillisecondsSince(start));
    }
    EXPECT_EQ(poses.Instances.size(), inView) << "a run that dropped work is a failed run";
    recorder.Record(std::format("skinned_extraction.characters_{}.in_view_{}", kCharacters, inView), "ms",
                    Bench::Median(samples));
}

// What a mesh pays once, as it loads, for the boxes its joints are bounded by.
void MeasureJointBoxes(Bench::Recorder& recorder)
{
    constexpr std::size_t kVertices = 20000;
    SkinnedBody body = BranchingBody();
    for (std::size_t v = 0; body.Vertices.size() < kVertices; ++v)
        body.AddVertex(body.Vertices[v].Position, { .Joints = { 1, 2, 3, 4 }, .Weights = { 85, 70, 60, 40 } });
    std::vector<double> samples;
    for (int load = 0; load < 100; ++load)
    {
        const auto start = Bench::Clock::now();
        const std::vector<SkinnedJointBox> boxes = body.JointBoxes();
        samples.push_back(Bench::MillisecondsSince(start));
        ASSERT_EQ(boxes.size(), kJoints);
    }
    recorder.Record(std::format("skinned_mesh.joint_boxes.vertices_{}", kVertices), "ms", Bench::Median(samples));
}
}

TEST(SkinnedExtractionBench, Generate)
{
    const char* out = std::getenv("SENCHA_SKINNED_EXTRACTION_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_SKINNED_EXTRACTION_BENCH_OUT to record the skinned extraction bench";
    const std::filesystem::path json(out);
    if (json.has_parent_path())
        std::filesystem::create_directories(json.parent_path());
    Bench::Recorder recorder;
    for (const std::size_t inView : { std::size_t{ 0 }, std::size_t{ 32 }, kCharacters })
        Measure(recorder, inView);
    MeasureJointBoxes(recorder);
    ASSERT_TRUE(recorder.WriteJson(json)) << "cannot write " << json.generic_string();
}
