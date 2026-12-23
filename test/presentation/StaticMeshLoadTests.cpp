// A mesh file loaded and reloaded through its loader onto a real device, where the cache keeps its triangles.

#include <assets/static_mesh/MeshSerializer.h>
#include <assets/static_mesh/StaticMeshAssetLoader.h>
#include <assets/static_mesh/StaticMeshPrimitives.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/GraphicsServices.h>
#include <platform/PlatformServices.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <DeviceTestSupport.h>
#include <MemoryContent.h>
#include <gtest/gtest.h>

namespace
{
AssetStaging StageCube(StaticMeshAssetLoader& loader, LoggingProvider& logging, float size)
{
    std::vector<std::byte> bytes;
    EXPECT_TRUE(MeshSerializer(logging).WriteToBytes(StaticMeshPrimitives::BuildCube(size), bytes));
    return loader.LoadStaged({ .Type = AssetType::StaticMesh, .SourceKind = AssetSourceKind::File,
                               .Path = "asset://cube.smesh", .Content = MemoryContent(std::move(bytes)) },
                             AssetCatalog{});
}

bool HasASideAt(const MeshTriangles* triangles, float x)
{
    const FacingPointQuery query{ .From = Vec3d(x, 0.1f, 0.1f), .WantedNormal = Vec3d(1.0f, 0.0f, 0.0f),
                                  .Reach = 0.01f, .LargestFacingAngle = 0.1f };
    return triangles != nullptr && triangles->NearestFacing(query, Transform3f::Identity(), ~0u).has_value();
}
}

TEST(StaticMeshLoad, TheTrianglesOfALoadedMeshAreKeptAndFollowAReload)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; a device needs a window system";
    LoggingProvider logging;
    EngineConfig config;
    config.Window.Width = 320;
    config.Window.Height = 240;
    PlatformServices platform(logging);
    SdlWindow* window = platform.CreatePrimaryWindow(config.Window);
    ASSERT_NE(window, nullptr);
    GraphicsServices graphics(logging, config, *window, platform.Windows);
    ASSERT_TRUE(graphics.IsValid());
    StaticMeshCache meshes(logging, GpuBuffers(&graphics.Buffers));
    StaticMeshAssetLoader loader(logging, &meshes);

    const StaticMeshHandle mesh = loader.CommitTyped(StageCube(loader, logging, 1.0f));
    ASSERT_TRUE(mesh.IsValid());
    EXPECT_TRUE(HasASideAt(meshes.Triangles(mesh), 0.5f));

    ASSERT_TRUE(loader.CommitReload(StageCube(loader, logging, 4.0f)));
    EXPECT_TRUE(HasASideAt(meshes.Triangles(mesh), 2.0f));
    EXPECT_FALSE(HasASideAt(meshes.Triangles(mesh), 0.5f));
    EXPECT_EQ(meshes.ReloadCount(mesh), 1u);
}
