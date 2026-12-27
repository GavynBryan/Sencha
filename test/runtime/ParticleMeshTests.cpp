// Mesh particles (docs/renderer/particles.md, "Mesh particles"): the record a
// mesh particle is drawn from, scaled to its size and turned by its spin or its
// velocity, the frame's runs and budget, and what an unresolved mesh does.

#include "ParticleTestContent.h"

#include <math/OctahedralVector.h>
#include <render/PackedColor.h>
#include <render/extract/ParticleExtraction.h>
#include <render/static_mesh/GpuStaticMesh.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <string>
#include <vector>

namespace
{
constexpr std::uint32_t kEverything = std::numeric_limits<std::uint32_t>::max();
constexpr const char* kCube = "asset://meshes/dev/cube.smesh";
constexpr const char* kShard = "asset://meshes/dev/shard.smesh";

// Stands for the engine's StaticMeshCache: residency by path, no device.
struct Meshes
{
    GpuStaticMesh Cube;
    GpuStaticMesh Shard;

    Meshes()
    {
        Cube.VertexBuffer = BufferHandle{ 1, 1 };
        Cube.IndexBuffer = BufferHandle{ 2, 1 };
        Cube.IndexCount = 36;
        Cube.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
        Shard.VertexBuffer = BufferHandle{ 3, 1 };
        Shard.IndexBuffer = BufferHandle{ 4, 1 };
        Shard.IndexCount = 12;
        Shard.LocalBounds = Aabb3d(Vec3d(-0.1f, -0.1f, -2.0f), Vec3d(0.1f, 0.1f, 0.0f));
    }

    mutable std::uint32_t Finds = 0;

    ParticleMeshSource Source(std::uint32_t budget = kEverything) const
    {
        return { .Find = [this](std::string_view path) {
                     ++Finds;
                     return path == kCube ? kCubeHandle : path == kShard ? kShardHandle : StaticMeshHandle{};
                 },
                 .Get = [this](StaticMeshHandle mesh) -> const GpuStaticMesh* {
                     return mesh == kCubeHandle ? &Cube : mesh == kShardHandle ? &Shard : nullptr;
                 },
                 .Budget = budget };
    }

    static constexpr StaticMeshHandle kCubeHandle{ 1, 1 };
    static constexpr StaticMeshHandle kShardHandle{ 2, 1 };
};

std::string MeshEffect(std::string_view mesh, std::string_view extra = {}, std::string_view spin = "[-200, 200]")
{
    return std::format(R"({{ "emitters": [ {{ "render": "mesh", "mesh": "{}", "max_particles": 64,
        "bursts": [ {{ "count": 8 }} ], "lifetime": [10, 10], "shape": "cone", "angle": 40, "speed": [2, 4],
        "size": [0.2, 0.4], "rotation": [0, 360], "spin": {}{} }} ] }})", mesh, spin, extra);
}

float Snorm(std::uint32_t half)
{
    return std::max(static_cast<float>(static_cast<std::int16_t>(half & 0xFFFFu)) / 32767.0f, -1.0f);
}

// The turn particle_mesh.vert.glsl unpacks.
Quatf TurnOf(const ParticleMeshInstance& instance)
{
    Quatf q;
    q.X = Snorm(instance.Rotation[0]);
    q.Y = Snorm(instance.Rotation[0] >> 16);
    q.Z = Snorm(instance.Rotation[1]);
    q.W = Snorm(instance.Rotation[1] >> 16);
    const float length = std::sqrt(q.X * q.X + q.Y * q.Y + q.Z * q.Z + q.W * q.W);
    return q * (1.0f / length);
}

Vec3d PositionOf(const ParticleMeshInstance& instance)
{
    return Vec3d(instance.Position[0], instance.Position[1], instance.Position[2]);
}

// Where particle_mesh.vert.glsl puts a vertex of the mesh.
Vec3d Placed(const ParticleMeshInstance& instance, const Vec3d& vertex)
{
    return PositionOf(instance) + TurnOf(instance).RotateVector(vertex * instance.Scale);
}

std::array<Vec3d, 8> Corners(const Aabb3d& box)
{
    std::array<Vec3d, 8> corners;
    for (int n = 0; n < 8; ++n)
        corners[n] = Vec3d(n & 1 ? box.Max.X : box.Min.X, n & 2 ? box.Max.Y : box.Min.Y, n & 4 ? box.Max.Z : box.Min.Z);
    return corners;
}

const CameraRenderData kView = ParticleTestContent::CameraLooking(Vec3d(0.0f, 4.0f, 12.0f), Vec3d(0.0f, 1.0f, 0.0f));
} // namespace

// Scaled so the sphere about its origin holding the mesh is the particle's size
// across: no vertex reaches past MaxReach, at any turn, so culling by the
// particles' box grown by it never hides a mesh in view.
TEST(ParticleMesh, AMeshIsScaledToItsSizeAndNeverReachesPastItsReach)
{
    const Meshes meshes;
    for (const char* mesh : { kCube, kShard })
    {
        ParticleTestContent content;
        const DataAssetHandle effect = content.Add("asset://fx/chips.sdata", MeshEffect(mesh));
        (void)content.Emit(effect);
        content.Advance(0.3);
        ParticleExtractor extractor;
        ParticleRenderFrame frame;
        extractor.Extract(content.Runtime, kView, nullptr, kEverything, frame, meshes.Source());
        ASSERT_EQ(frame.MeshInstances.size(), 8u) << mesh;
        EXPECT_TRUE(frame.Instances.empty()) << "mesh particles draw no quads";
        const float reach = ParticleTestContent::Compile(MeshEffect(mesh))->Emitters[0].MaxReach;
        EXPECT_FLOAT_EQ(reach, 0.2f);
        const Aabb3d& bounds = mesh == kCube ? meshes.Cube.LocalBounds : meshes.Shard.LocalBounds;
        float farthest = 0.0f;
        for (const ParticleMeshInstance& instance : frame.MeshInstances)
            for (const Vec3d& corner : Corners(bounds))
                farthest = std::max(farthest, (Placed(instance, corner) - PositionOf(instance)).Magnitude());
        EXPECT_LE(farthest, reach + 1.0e-4f) << mesh;
        EXPECT_GT(farthest, 0.1f - 1.0e-4f) << "and is as large as its size says";
    }
}

TEST(ParticleMesh, AnEffectsColorMultipliesWhatItsEmittersAuthored)
{
    constexpr Vec3d kAuthored(1.0f, 0.25f, 0.5f);
    constexpr Vec3d kGiven(0.25f, 1.0f, 0.0f);
    constexpr std::string_view kColored = R"(, "color_over_life": [ { "at": 0, "color": [1, 0.25, 0.5] } ])";
    const auto quads = [&](std::string_view extra) {
        return std::format(R"({{ "emitters": [ {{ "bursts": [ {{ "count": 4 }} ], "lifetime": [10, 10]{}{} }} ] }})",
                           extra, kColored);
    };
    const std::string ribbon = std::format(
        R"({{ "emitters": [ {{ "render": "ribbon", "rate": 20, "lifetime": [10, 10]{} }} ] }})", kColored);
    const Meshes meshes;
    for (const std::string& effect : { MeshEffect(kCube, kColored), quads(""), quads(R"(, "sort": true)"), ribbon })
    {
        ParticleTestContent content;
        const ParticleEffectHandle handle = content.Hold(content.Add("asset://fx/chips.sdata", effect), Vec3d::Zero());
        content.Follow(handle, Vec3d(0.5f, 0.0f, 0.0f), 0.2);
        for (const Vec3d& given : { Vec3d::One(), kGiven })
        {
            content.Runtime.SetColor(handle, given);
            ParticleRenderFrame frame;
            ParticleExtractor{}.Extract(content.Runtime, kView, nullptr, kEverything, frame, meshes.Source());
            ASSERT_GT(frame.MeshInstances.size() + frame.Instances.size(), 0u) << effect;
            const std::uint32_t expected = PackColor(kAuthored.ScaledBy(given), 0.0f);
            for (const ParticleMeshInstance& instance : frame.MeshInstances)
                EXPECT_EQ(instance.Color & 0xFFFFFFu, expected) << effect;
            for (const ParticleRenderInstance& instance : frame.Instances)
                EXPECT_EQ(instance.Color & 0xFFFFFFu, expected) << effect;
        }
    }
}

TEST(ParticleMesh, AColorAboveOneIsHeldToOneBeforeItFades)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/smoke.sdata", R"({ "emitters": [ { "bursts": [ { "count": 4 } ],
        "lifetime": [10, 10], "opacity_over_life": [ { "at": 0, "value": 0.5 } ],
        "color_over_life": [ { "at": 0, "color": [0.8, 0.25, 1] } ] } ] })");
    const ParticleEffectHandle handle = content.Hold(effect, Vec3d::Zero());
    content.Advance(0.1);
    content.Runtime.SetColor(handle, Vec3d(2.0f, 2.0f, 2.0f));
    ParticleRenderFrame frame;
    ParticleExtractor{}.Extract(content.Runtime, kView, nullptr, kEverything, frame, {});
    ASSERT_EQ(frame.Instances.size(), 4u);
    for (const ParticleRenderInstance& instance : frame.Instances)
        EXPECT_EQ(instance.Color, PackColor(Vec3d(0.5f, 0.25f, 0.5f), 0.5f));
}

// A tumbling mesh turns by its spin about an axis of its own while it moves;
// at rest it holds its turn (ParticleCollision.ARestingParticleHoldsItsTurn).
TEST(ParticleMesh, ATumblingMeshTurnsWhileItMoves)
{
    const Meshes meshes;
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/chips.sdata", MeshEffect(kCube, {}, "[200, 400]"));
    (void)content.Emit(effect);
    ParticleExtractor extractor;
    ParticleRenderFrame before;
    ParticleRenderFrame after;
    extractor.Extract(content.Runtime, kView, nullptr, kEverything, before, meshes.Source());
    content.Advance(0.1);
    extractor.Extract(content.Runtime, kView, nullptr, kEverything, after, meshes.Source());
    ASSERT_EQ(before.MeshInstances.size(), after.MeshInstances.size());
    for (std::size_t n = 0; n < after.MeshInstances.size(); ++n)
    {
        const Quatf a = TurnOf(before.MeshInstances[n]);
        const Quatf b = TurnOf(after.MeshInstances[n]);
        // At least 20 degrees in a tenth of a second: cos(10 degrees) is under 0.985.
        EXPECT_LT(std::abs(a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W), 0.985f) << "it spins while it flies";
    }
}

// Oriented by velocity, a mesh's forward (-z) points the way it moves.
TEST(ParticleMesh, AVelocityOrientedMeshPointsItsForwardWhereItMoves)
{
    const Meshes meshes;
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/shards.sdata", MeshEffect(kShard, R"(, "orient": "velocity", "gravity": 1)"));
    (void)content.Emit(effect, Vec3d::Zero(), 3, Vec3d(1.0f, 0.2f, 0.0f));
    content.Advance(0.2);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, kView, nullptr, kEverything, frame, meshes.Source());
    ASSERT_EQ(frame.MeshInstances.size(), 8u);
    std::vector<Vec3d> velocities;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
        velocities.emplace_back(columns.VelocityX[index], columns.VelocityY[index], columns.VelocityZ[index]);
    });
    for (std::size_t n = 0; n < velocities.size(); ++n)
    {
        const Vec3d forward = TurnOf(frame.MeshInstances[n]).RotateVector(Vec3d::Forward());
        EXPECT_GT(forward.Dot(velocities[n].Normalized()), 0.9995f) << n;
    }
}

// Mesh particles keep their own budget, the nearest kept; a run is a stretch
// of instances sharing a mesh, so emitters with one mesh share a draw.
TEST(ParticleMesh, TheFrameDrawsRunsOfOneMeshWithinItsOwnBudget)
{
    const Meshes meshes;
    ParticleTestContent content;
    const DataAssetHandle cubes = content.Add("asset://fx/cubes.sdata", MeshEffect(kCube, R"(, "speed": [0, 0])"));
    const DataAssetHandle shards = content.Add("asset://fx/shards.sdata", MeshEffect(kShard, R"(, "speed": [0, 0])"));
    (void)content.Emit(cubes, Vec3d(0.0f, 0.0f, -30.0f), 1);
    (void)content.Emit(cubes, Vec3d(0.0f, 0.0f, -20.0f), 2);
    (void)content.Emit(shards, Vec3d(0.0f, 0.0f, -10.0f), 3);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, kView, nullptr, kEverything, frame, meshes.Source());
    EXPECT_EQ(frame.MeshParticlesVisible, 24u);
    ASSERT_EQ(frame.MeshDraws.size(), 2u) << "the two cube emitters, farthest first, share one draw";
    EXPECT_EQ(frame.MeshDraws[0].IndexCount, 36u);
    EXPECT_EQ(frame.MeshDraws[0].InstanceCount, 16u);
    EXPECT_EQ(frame.MeshDraws[1].FirstInstance, 16u);
    EXPECT_EQ(frame.MeshDraws[1].IndexBuffer, meshes.Shard.IndexBuffer);

    extractor.Extract(content.Runtime, kView, nullptr, kEverything, frame, meshes.Source(12));
    EXPECT_EQ(frame.MeshInstances.size(), 12u);
    EXPECT_EQ(frame.MeshParticlesOverBudget, 12u) << "the farthest cubes are left out first";
    ASSERT_EQ(frame.MeshDraws.size(), 2u);
    EXPECT_EQ(frame.MeshDraws[0].InstanceCount, 4u) << "the nearer cubes keep their nearest four";
    EXPECT_EQ(frame.MeshDraws[1].InstanceCount, 8u);
    EXPECT_EQ(frame.ParticlesOverBudget, 0u) << "the quad budget is not theirs";
}

// A mesh that is not resident draws nothing and is counted, so a frame that
// left mesh particles out cannot read as a cheap one.
TEST(ParticleMesh, AMeshThatIsNotResidentIsCountedNotDrawn)
{
    const Meshes meshes;
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://fx/lost.sdata", MeshEffect("asset://meshes/missing.smesh")));
    (void)content.Emit(content.Add("asset://fx/cubes.sdata", MeshEffect(kCube)), Vec3d(1.0f, 0.0f, 0.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, kView, nullptr, kEverything, frame, meshes.Source());
    EXPECT_EQ(frame.MeshParticlesUnresolved, 8u);
    EXPECT_EQ(frame.MeshInstances.size(), 8u);
    extractor.Extract(content.Runtime, kView, nullptr, kEverything, frame);
    EXPECT_EQ(frame.MeshParticlesUnresolved + frame.MeshParticlesOverBudget, 16u)
        << "with no meshes and no budget, none is drawn and every one is counted";
    EXPECT_TRUE(frame.MeshInstances.empty());
}

TEST(ParticleMesh, AnEffectsMeshIsFoundByItsPathOnceWhileItPlays)
{
    const Meshes meshes;
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://fx/cubes.sdata", MeshEffect(kCube)));
    (void)content.Emit(content.Add("asset://fx/lost.sdata", MeshEffect("asset://meshes/missing.smesh")),
                       Vec3d(1.0f, 0.0f, 0.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    for (int drawn = 0; drawn < 3; ++drawn)
        extractor.Extract(content.Runtime, kView, nullptr, kEverything, frame, meshes.Source());
    EXPECT_EQ(frame.MeshInstances.size(), 8u);
    EXPECT_EQ(meshes.Finds, 4u) << "the resident cube once; the missing mesh each frame until it is resident";
}

TEST(ParticleMesh, TheCompilerAsksForAMeshAndRefusesWhatAnOpaqueMeshCannotShow)
{
    const struct
    {
        std::string Json;
        const char* Field;
    } refused[] = {
        { R"({ "emitters": [ { "render": "mesh", "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })", "mesh" },
        { MeshEffect(kCube, R"(, "additive": 0.5)"), "additive" },
        { MeshEffect(kCube, R"(, "sort": true)"), "sort" },
        { MeshEffect(kCube, R"(, "opacity_over_life": [ { "at": 0, "value": 1 }, { "at": 1, "value": 0 } ])"),
          "opacity_over_life" },
        { MeshEffect(kCube, R"(, "facing": "flat")"), "facing" },
        { MeshEffect(kCube, R"(, "flipbook": { "columns": 2, "rows": 1 })"), "flipbook" },
        { R"({ "emitters": [ { "mesh": "asset://meshes/dev/cube.smesh", "bursts": [ { "count": 1 } ],
              "lifetime": [1, 1] } ] })", "mesh" },
        { R"({ "emitters": [ { "orient": "velocity", "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })", "orient" },
    };
    for (const auto& test : refused)
    {
        const std::optional<JsonValue> data = JsonParse(test.Json);
        ASSERT_TRUE(data.has_value()) << test.Json;
        ParticleEffect effect;
        std::vector<AssetRef> dependencies;
        std::string error;
        EXPECT_FALSE(CompileParticleEffect(*data, effect, dependencies, error)) << test.Json;
        EXPECT_NE(error.find(test.Field), std::string::npos) << error;
    }

    const std::optional<JsonValue> data = JsonParse(MeshEffect(kCube));
    ParticleEffect effect;
    std::vector<AssetRef> dependencies;
    std::string error;
    ASSERT_TRUE(CompileParticleEffect(*data, effect, dependencies, error)) << error;
    ASSERT_EQ(dependencies.size(), 1u);
    EXPECT_EQ(dependencies[0].Type, AssetType::StaticMesh) << "the mesh loads with the effect";
    EXPECT_EQ(dependencies[0].Path, kCube);
}
