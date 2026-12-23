// The triangles a mesh keeps in main memory: how much of it every mesh together may take, what happens to
// one there is no room for, and how a reload under the same handle is told apart.

#include "../support/CapturedLog.h"
#include "../support/MemoryContent.h"

#include <assets/static_mesh/MeshSerializer.h>
#include <assets/static_mesh/StaticMeshAssetLoader.h>
#include <assets/static_mesh/StaticMeshPrimitives.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <render/static_mesh/StaticMeshCVars.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <gtest/gtest.h>

#include <any>
#include <string>

namespace
{
MeshTriangles CubeTriangles() { return MeshTriangles(StaticMeshPrimitives::BuildCube(1.0f)); }
const std::size_t kCubeBytes = CubeTriangles().Bytes();

struct StaticMeshCacheTest : testing::Test
{
    StaticMeshHandle AddCube(std::string_view path) { return Meshes.Adopt(path, GpuStaticMesh{}, CubeTriangles()); }
    [[nodiscard]] bool HasTriangles(StaticMeshHandle mesh) const { return Meshes.Triangles(mesh) != nullptr; }

    LoggingProvider Logging;
    CapturedLog& Log = Logging.AddSink<CapturedLog>();
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
};
}

TEST_F(StaticMeshCacheTest, TrianglesAreKeptAtTheLimitAndRefusedOneByteUnderIt)
{
    Meshes.SetMaxKeptTriangleBytes(kCubeBytes * 2);
    const StaticMeshHandle first = AddCube("asset://first.smesh");
    const StaticMeshHandle second = AddCube("asset://second.smesh");
    EXPECT_TRUE(HasTriangles(first));
    EXPECT_TRUE(HasTriangles(second));
    EXPECT_TRUE(Log.Warnings().empty());

    const StaticMeshHandle third = AddCube("asset://third.smesh");
    EXPECT_TRUE(Meshes.IsAlive(third)) << "it draws all the same";
    EXPECT_FALSE(HasTriangles(third));
    EXPECT_TRUE(HasTriangles(first)) << "those loaded before keep theirs";

    Meshes.Release(second);
    Meshes.SetMaxKeptTriangleBytes(kCubeBytes * 2 - 1);
    EXPECT_FALSE(HasTriangles(AddCube("asset://fourth.smesh")));
}

TEST_F(StaticMeshCacheTest, RefusalsAreLoggedOnceAtEachEnd)
{
    Meshes.SetMaxKeptTriangleBytes(kCubeBytes);
    (void)AddCube("asset://kept.smesh");
    const StaticMeshHandle refused = AddCube("asset://refused.smesh");
    const StaticMeshHandle refusedToo = AddCube("asset://refused_too.smesh");
    ASSERT_EQ(Log.Warnings().size(), 1u);
    EXPECT_NE(Log.Warnings()[0].find("asset://refused.smesh"), std::string::npos);
    EXPECT_NE(Log.Warnings()[0].find("decals.max_receiver_bytes"), std::string::npos);

    Meshes.Release(refused);
    ASSERT_TRUE(Meshes.ReloadInPlace("asset://refused_too.smesh", GpuStaticMesh{}, CubeTriangles()));
    EXPECT_EQ(Log.Count(LogLevel::Info, "refused room"), 0u) << "one is still without";
    EXPECT_EQ(Log.Warnings().size(), 1u);
    Meshes.Release(refusedToo);
    EXPECT_EQ(Log.Count(LogLevel::Info, "refused room for its triangles; 2 were"), 1u);

    (void)AddCube("asset://refused.smesh");
    EXPECT_EQ(Log.Warnings().size(), 2u) << "a new run of refusals";
}

TEST_F(StaticMeshCacheTest, UnloadingAMeshMakesRoomForTheNext)
{
    Meshes.SetMaxKeptTriangleBytes(kCubeBytes);
    for (const char* path : { "asset://a.smesh", "asset://b.smesh", "asset://c.smesh" })
    {
        const StaticMeshHandle mesh = AddCube(path);
        EXPECT_TRUE(HasTriangles(mesh)) << path;
        Meshes.Release(mesh);
        EXPECT_FALSE(HasTriangles(mesh)) << path;
    }
}

TEST_F(StaticMeshCacheTest, AMeshAskedForTwiceTakesRoomOnce)
{
    Meshes.SetMaxKeptTriangleBytes(kCubeBytes * 2);
    const StaticMeshHandle mesh = AddCube("asset://a.smesh");
    EXPECT_EQ(AddCube("asset://a.smesh"), mesh);
    EXPECT_TRUE(HasTriangles(AddCube("asset://b.smesh")));
}

TEST_F(StaticMeshCacheTest, AReloadKeepsTheHandleSwapsTheTrianglesAndIsCounted)
{
    // Room for one, so the old triangles must go before the new ones are weighed.
    Meshes.SetMaxKeptTriangleBytes(kCubeBytes);
    const StaticMeshHandle mesh = AddCube("asset://a.smesh");
    EXPECT_EQ(Meshes.ReloadCount(mesh), 0u);

    const MeshTriangles larger(StaticMeshPrimitives::BuildCube(4.0f));
    GpuStaticMesh newBuffers;
    newBuffers.VertexCount = 7;
    ASSERT_TRUE(Meshes.ReloadInPlace("asset://a.smesh", newBuffers, larger));
    EXPECT_EQ(Meshes.ReloadCount(mesh), 1u);
    EXPECT_EQ(Meshes.Get(mesh)->VertexCount, 7u);
    ASSERT_TRUE(HasTriangles(mesh));
    const FacingPointQuery fromTheRight{ .From = Vec3d(2.5f, 0.1f, 0.1f), .WantedNormal = Vec3d(1.0f, 0.0f, 0.0f),
                                         .Reach = 1.0f, .LargestFacingAngle = 0.1f };
    EXPECT_TRUE(Meshes.Triangles(mesh)->NearestFacing(fromTheRight, Transform3f::Identity(), ~0u).has_value());

    ASSERT_TRUE(Meshes.ReloadInPlace("asset://a.smesh", GpuStaticMesh{}, MeshTriangles{}));
    EXPECT_EQ(Meshes.ReloadCount(mesh), 2u);
    EXPECT_FALSE(HasTriangles(mesh));
    EXPECT_FALSE(Meshes.ReloadInPlace("asset://absent.smesh", GpuStaticMesh{}, MeshTriangles{}));
    EXPECT_FALSE(Meshes.ReloadInPlace("asset://a.smesh", StaticMeshPrimitives::BuildCube(1.0f), CubeTriangles()))
        << "there is no device to put it on";
    EXPECT_EQ(Meshes.ReloadCount(mesh), 2u);

    // Another mesh in the same slot starts again.
    Meshes.Release(mesh);
    EXPECT_EQ(Meshes.ReloadCount(AddCube("asset://b.smesh")), 0u);
}

TEST_F(StaticMeshCacheTest, ARefusedMeshGetsItsTrianglesWhenItReloadsAndThereIsRoom)
{
    Meshes.SetMaxKeptTriangleBytes(kCubeBytes);
    const StaticMeshHandle first = AddCube("asset://first.smesh");
    const StaticMeshHandle refused = AddCube("asset://refused.smesh");
    Meshes.Release(first);
    EXPECT_FALSE(HasTriangles(refused)) << "room alone gives it none";
    ASSERT_TRUE(Meshes.ReloadInPlace("asset://refused.smesh", GpuStaticMesh{}, CubeTriangles()));
    EXPECT_TRUE(HasTriangles(refused));
    EXPECT_EQ(Log.Count(LogLevel::Info, "refused room"), 1u);
}

TEST_F(StaticMeshCacheTest, TheCVarSetsTheLimitAtStartAndLive)
{
    ConsoleRegistry console;
    console.QueuePendingAssignment("decals.max_receiver_bytes", std::to_string(kCubeBytes), { .Description = "config" });
    RegisterStaticMeshCVars(console, Meshes);
    EXPECT_TRUE(HasTriangles(AddCube("asset://a.smesh")));
    EXPECT_FALSE(HasTriangles(AddCube("asset://b.smesh")));

    ASSERT_TRUE(console
                    .SetCVarFromString("decals.max_receiver_bytes", std::to_string(kCubeBytes * 2),
                                       { .Description = "test" }, ConsolePhase::EngineReady)
                    .Succeeded());
    EXPECT_TRUE(HasTriangles(AddCube("asset://c.smesh")));
}

TEST_F(StaticMeshCacheTest, LoadingAMeshStagesItsTriangles)
{
    MeshSerializer serializer(Logging);
    std::vector<std::byte> bytes;
    ASSERT_TRUE(serializer.WriteToBytes(StaticMeshPrimitives::BuildCube(1.0f), bytes));
    StaticMeshAssetLoader loader(Logging, &Meshes);
    const AssetRecord record{ .Type = AssetType::StaticMesh, .SourceKind = AssetSourceKind::File,
                              .Path = "asset://cube.smesh", .Content = MemoryContent(std::move(bytes)) };

    const AssetStaging staged = loader.LoadStaged(record, AssetCatalog{});
    const auto* mesh = std::any_cast<StagedStaticMesh>(&staged.Payload);
    ASSERT_NE(mesh, nullptr) << staged.Error;
    EXPECT_EQ(mesh->Triangles.Bytes(), kCubeBytes);
}
