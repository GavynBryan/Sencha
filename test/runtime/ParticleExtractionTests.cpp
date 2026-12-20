// Particles in render form: culled by their emitters' reach, farthest emitter
// first, the nearest kept when the budget is full, and each particle's size,
// colour and coverage packed for the billboard pass.

#include "ParticleTestContent.h"

#include <jobs/JobSystem.h>
#include <math/HalfFloat.h>
#include <math/OctahedralVector.h>
#include <render/extract/ParticleExtraction.h>
#include <render/static_mesh/GpuStaticMesh.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <memory>

namespace
{
// Looking down -Z from the origin, a 90 degree square view.
CameraRenderData CameraAtOrigin()
{
    return ParticleTestContent::CameraLooking(Vec3d::Zero(), Vec3d(0.0f, 0.0f, -1.0f));
}

constexpr const char* kStill = R"({ "emitters": [ { "max_particles": 64, "bursts": [ { "count": 10 } ],
    "lifetime": [5, 5], "size": [0.5, 0.5] } ] })";

float DistanceOf(const ParticleRenderInstance& instance)
{
    return Vec3d(instance.Position[0], instance.Position[1], instance.Position[2]).Magnitude();
}
} // namespace

TEST(ParticleExtraction, NothingLivingExtractsNothing)
{
    ParticleTestContent content;
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    frame.Instances.resize(3);
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 1000, frame);
    EXPECT_TRUE(frame.Instances.empty()) << "last frame's are cleared";
    EXPECT_EQ(frame.EmittersVisible, 0u);
    EXPECT_EQ(frame.ParticlesOverBudget, 0u);
}

TEST(ParticleExtraction, CullsEmittersByWhatTheirQuadsReach)
{
    ParticleTestContent content;
    const DataAssetHandle still = content.Add("asset://fx/still.sdata", kStill);
    (void)content.Emit(still, Vec3d(0.0f, 0.0f, 10.0f));
    // Just left of the view's edge at z = -10, but a 0.5 m quad reaches back in.
    (void)content.Emit(still, Vec3d(-10.2f, 0.0f, -10.0f));
    (void)content.Emit(still, Vec3d(-20.0f, 0.0f, -10.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 1000, frame);
    EXPECT_EQ(frame.EmittersCulled, 2u) << "behind the camera, and well outside the view";
    EXPECT_EQ(frame.EmittersVisible, 1u);
    EXPECT_EQ(frame.Instances.size(), 10u);
}

TEST(ParticleExtraction, DrawsTheFarthestEmitterFirst)
{
    ParticleTestContent content;
    const DataAssetHandle still = content.Add("asset://fx/still.sdata", kStill);
    (void)content.Emit(still, Vec3d(0.0f, 0.0f, -5.0f));
    (void)content.Emit(still, Vec3d(0.0f, 0.0f, -40.0f));
    (void)content.Emit(still, Vec3d(1.0f, 0.0f, -20.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 1000, frame);
    ASSERT_EQ(frame.Instances.size(), 30u);
    EXPECT_NEAR(DistanceOf(frame.Instances[0]), 40.0f, 0.01f);
    EXPECT_NEAR(DistanceOf(frame.Instances[10]), 20.0f, 0.1f);
    EXPECT_NEAR(DistanceOf(frame.Instances[29]), 5.0f, 0.01f);
    EXPECT_NEAR(frame.CameraRight.X, 1.0f, 1e-6f);
    EXPECT_NEAR(frame.CameraUp.Y, 1.0f, 1e-6f);
}

TEST(ParticleExtraction, AFullBudgetDropsTheFarthestParticlesFirst)
{
    ParticleTestContent content;
    const DataAssetHandle still = content.Add("asset://fx/still.sdata", kStill);
    (void)content.Emit(still, Vec3d(0.0f, 0.0f, -5.0f));
    (void)content.Emit(still, Vec3d(0.0f, 0.0f, -40.0f));
    (void)content.Emit(still, Vec3d(0.0f, 0.0f, -20.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 15, frame);
    EXPECT_EQ(frame.ParticlesVisible, 30u);
    EXPECT_EQ(frame.ParticlesOverBudget, 15u);
    ASSERT_EQ(frame.Instances.size(), 15u);
    for (std::size_t i = 0; i < 5; ++i)
        EXPECT_NEAR(DistanceOf(frame.Instances[i]), 20.0f, 0.01f) << "part of the middle emitter";
    for (std::size_t i = 5; i < 15; ++i)
        EXPECT_NEAR(DistanceOf(frame.Instances[i]), 5.0f, 0.01f) << "all of the nearest";

    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 0, frame);
    EXPECT_TRUE(frame.Instances.empty());
    EXPECT_EQ(frame.ParticlesOverBudget, 30u);
}

TEST(ParticleExtraction, ASortedEmitterDrawsItsOwnParticlesFarthestFirst)
{
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://fx/cloud.sdata", R"({ "emitters": [ { "max_particles": 64,
        "bursts": [ { "count": 50 } ], "lifetime": [5, 5], "shape": "sphere", "radius": 3, "sort": true } ] })"),
                       Vec3d(0.0f, 0.0f, -10.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 1000, frame);
    ASSERT_EQ(frame.Instances.size(), 50u);
    for (std::size_t i = 0; i + 1 < frame.Instances.size(); ++i)
        EXPECT_GE(DistanceOf(frame.Instances[i]) + 1e-5f, DistanceOf(frame.Instances[i + 1]));
}

TEST(ParticleExtraction, PacksPremultipliedColourCoverageAndTheTexturesGrid)
{
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://fx/paint.sdata", R"({ "emitters": [
        { "max_particles": 4, "bursts": [ { "count": 1 } ], "lifetime": [5, 5], "size": [0.4, 0.4], "emissive": 3,
          "color_over_life": [ { "at": 0, "color": [1, 0.25, 0] } ],
          "opacity_over_life": [ { "at": 0, "value": 0.5 } ],
          "flipbook": { "columns": 4, "rows": 2, "start_frame": [5, 5] } },
        { "max_particles": 4, "bursts": [ { "count": 1 } ], "lifetime": [5, 5], "additive": 1 } ] })"),
                       Vec3d(0.0f, 0.0f, -10.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 1000, frame);
    ASSERT_EQ(frame.Instances.size(), 2u);
    const ParticleRenderInstance* paint = nullptr;
    const ParticleRenderInstance* glow = nullptr;
    const auto emissive = [](const ParticleRenderInstance& instance) {
        return HalfToFloat(static_cast<std::uint16_t>(instance.EmissiveShape & 0xFFFFu));
    };
    for (const ParticleRenderInstance& instance : frame.Instances)
        (emissive(instance) == 3.0f ? paint : glow) = &instance;
    ASSERT_NE(paint, nullptr);
    ASSERT_NE(glow, nullptr);
    const auto channel = [](std::uint32_t color, int index) { return (color >> (index * 8)) & 0xFFu; };
    EXPECT_EQ(channel(paint->Color, 0), static_cast<std::uint32_t>(std::sqrt(0.5f) * 255.0f + 0.5f));
    EXPECT_EQ(channel(paint->Color, 1), static_cast<std::uint32_t>(std::sqrt(0.125f) * 255.0f + 0.5f));
    EXPECT_EQ(channel(paint->Color, 2), 0u);
    EXPECT_EQ(channel(paint->Color, 3), 128u) << "half covered";
    EXPECT_FLOAT_EQ(paint->HalfSize, 0.2f);
    EXPECT_EQ(paint->Appearance, kParticleNoTexture | 3u << 12 | 1u << 16 | 5u << 20)
        << "no texture (a plain square), four columns and two rows less one each, frame 5, facing the camera";
    EXPECT_EQ(paint->EmissiveShape >> 16, 0u) << "no turn";
    EXPECT_FLOAT_EQ(emissive(*glow), 1.0f);
    EXPECT_EQ(channel(glow->Color, 3), 0u) << "an additive particle covers nothing";
    EXPECT_EQ(channel(glow->Color, 0), 255u);
}

// Every way a record is written, enough of them to be written across workers,
// and a budget that leaves out part of the farthest emitter: the frame written
// across any number of workers is the serial frame, byte for byte.
TEST(ParticleExtraction, LightAndSoftEdgesAreInEveryQuadsAndRibbonsRecord)
{
    ParticleTestContent content;
    const char* const shared = R"("max_particles": 8, "bursts": [ { "count": 2 } ], "lifetime": [5, 5])";
    const DataAssetHandle lit = content.Add(
        "asset://fx/lit.sdata", std::format(R"({{ "emitters": [ {{ {0}, "lit": true, "soft": 0.12, "facing": "upright" }},
            {{ "max_particles": 8, "rate": 100, "duration": 1, "lifetime": [5, 5], "render": "ribbon", "lit": true,
               "soft": 2.5 }} ] }})", shared));
    const DataAssetHandle plain = content.Add("asset://fx/plain.sdata", std::format(R"({{ "emitters": [ {{ {0} }} ] }})", shared));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;

    (void)content.Emit(plain, Vec3d(0.0f, 0.0f, -10.0f));
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 1000, frame);
    ASSERT_EQ(frame.Instances.size(), 2u);
    EXPECT_EQ(frame.SoftParticles, 0u) << "nothing has the scene's depth read";
    EXPECT_EQ(frame.Instances[0].Appearance & kParticleLit, 0u);

    (void)content.Emit(lit, Vec3d(0.0f, 0.0f, -5.0f));
    content.Advance(0.05);
    extractor.Extract(content.Runtime, CameraAtOrigin(), nullptr, 1000, frame);
    std::uint32_t uprights = 0;
    std::uint32_t joints = 0;
    for (const ParticleRenderInstance& instance : frame.Instances)
    {
        if ((instance.Appearance & kParticleLit) == 0)
            continue;
        const auto shape = static_cast<ParticleQuadShape>((instance.Appearance >> 28) & 3u);
        const std::uint32_t centimetres = instance.AxisSoft >> 24;
        if (shape == ParticleQuadShape::Ribbon)
        {
            EXPECT_EQ(centimetres, 250u);
            ++joints;
            continue;
        }
        EXPECT_EQ(centimetres, 12u);
        EXPECT_EQ(UnpackOctahedral(instance.AxisSoft), Vec3d::Up()) << "beside its axis";
        ++uprights;
    }
    EXPECT_EQ(uprights, 2u);
    EXPECT_GT(joints, 0u);
    EXPECT_EQ(frame.SoftParticles, uprights + joints);
}

TEST(ParticleExtraction, RecordsWrittenAcrossWorkersAreTheSerialRecords)
{
    ParticleTestContent content({ .Particles = 131072, .BlockSize = 32, .Effects = 16, .SpawnRequests = 16 });
    const std::string common = R"("duration": 1000, "lifetime": [20, 20], "speed": [1, 3], "shape": "sphere", "radius": 4,
        "size": [0.05, 0.2], "size_over_life": [ { "at": 0, "value": 0.5 }, { "at": 1, "value": 1.5 } ])";
    const DataAssetHandle effect = content.Add("asset://fx/everything.sdata", R"({ "emitters": [
        { "max_particles": 6000, "rate": 3000, "spin": [-90, 90], "rotation": [0, 360],
          "opacity_over_life": [ { "at": 0, "value": 1 }, { "at": 1, "value": 0 } ], )" + common + R"( },
        { "max_particles": 6000, "rate": 3000, "facing": "velocity", )" + common + R"( },
        { "max_particles": 6000, "rate": 3000, "facing": "flat", "sort": true, "spin": [-45, 45],
          "flipbook": { "columns": 2, "rows": 2, "start_frame": [0, 3] }, )" + common + R"( },
        { "max_particles": 6000, "rate": 3000, "render": "ribbon", )" + common + R"( },
        { "max_particles": 6000, "rate": 3000, "render": "mesh", "mesh": "asset://meshes/chunk.smesh",
          "spin": [-180, 180], )" + common + R"( } ] })");
    (void)content.Runtime.Enqueue({ .Effect = effect, .Point = Vec3d(-6.0f, 0.0f, -30.0f), .Seed = 3 });
    (void)content.Runtime.Enqueue({ .Effect = effect, .Point = Vec3d(6.0f, 2.0f, -40.0f), .Seed = 5 });
    const ParticleEffectHandle local =
        content.Hold(effect, Vec3d(0.0f, -3.0f, -20.0f), 7, ParticleSimulationSpace::Local);
    const Quatf turned = Quatf::FromAxisAngle(Vec3d(0.0f, 1.0f, 0.0f), 0.7f);
    for (int frame = 0; frame < 120; ++frame)
        content.Follow(local, Vec3d(0.0f, -3.0f, -20.0f), 1.0 / 60.0, 0, turned);

    GpuStaticMesh chunk;
    chunk.VertexBuffer = BufferHandle{ 1, 1 };
    chunk.IndexBuffer = BufferHandle{ 2, 1 };
    chunk.IndexCount = 36;
    chunk.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
    const ParticleMeshSource meshes{ .Find = [](std::string_view) { return StaticMeshHandle{ 1, 1 }; },
                                     .Get = [&](StaticMeshHandle) { return &chunk; }, .Budget = 15000 };
    const CameraRenderData camera = CameraAtOrigin();
    ParticleExtractor serialExtractor;
    ParticleRenderFrame serial;
    serialExtractor.Extract(content.Runtime, camera, nullptr, 50000, serial, meshes);
    ASSERT_GE(serial.Instances.size() + serial.MeshInstances.size(), ParticleExtractor::kParallelRecords)
        << "enough records to be written across workers";
    ASSERT_GT(serial.ParticlesOverBudget, 0u) << "the budget leaves out part of an emitter";
    ASSERT_GT(serial.MeshParticlesOverBudget, 0u);

    for (const std::uint32_t workers : { 0u, 1u, 3u, 8u })
    {
        JobSystem jobs(workers);
        ParticleExtractor extractor;
        ParticleRenderFrame parallel;
        // Twice, so the second writes over the first frame's records.
        for (int pass = 0; pass < 2; ++pass)
            extractor.Extract(content.Runtime, camera, nullptr, 50000, parallel, meshes, &jobs);
        ASSERT_EQ(parallel.Instances.size(), serial.Instances.size()) << workers << " workers";
        ASSERT_EQ(parallel.MeshInstances.size(), serial.MeshInstances.size()) << workers << " workers";
        EXPECT_EQ(std::memcmp(parallel.Instances.data(), serial.Instances.data(),
                              serial.Instances.size() * sizeof(ParticleRenderInstance)),
                  0)
            << workers << " workers";
        EXPECT_EQ(std::memcmp(parallel.MeshInstances.data(), serial.MeshInstances.data(),
                              serial.MeshInstances.size() * sizeof(ParticleMeshInstance)),
                  0)
            << workers << " workers";
        ASSERT_EQ(parallel.MeshDraws.size(), serial.MeshDraws.size());
        for (std::size_t draw = 0; draw < serial.MeshDraws.size(); ++draw)
        {
            EXPECT_EQ(parallel.MeshDraws[draw].FirstInstance, serial.MeshDraws[draw].FirstInstance);
            EXPECT_EQ(parallel.MeshDraws[draw].InstanceCount, serial.MeshDraws[draw].InstanceCount);
        }
        EXPECT_EQ(parallel.ParticlesOverBudget, serial.ParticlesOverBudget);
        EXPECT_EQ(parallel.MeshParticlesOverBudget, serial.MeshParticlesOverBudget);
        EXPECT_EQ(parallel.EmittersVisible, serial.EmittersVisible);
    }
}
