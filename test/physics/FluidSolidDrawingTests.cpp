// What is solid of a fluid's surface as a mesh: docs/physics/fluid-volumes.md, "Solid patches".

#include <assets/static_mesh/MeshValidation.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <fluid/FluidSolidGeometry.h>
#include <physics/FluidSolidChanges.h>
#include <physics/FluidSolidShape.h>

#include <gtest/gtest.h>

namespace
{
constexpr FluidSolid kSlab{ .Thickness = 0.4f, .Rise = 0.1f };

FluidSolidTile FullTile()
{
    FluidSolidTile tile;
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
            tile.Set(u, v, 255);
    return tile;
}

const StaticMeshVertex* TopVertexAt(const MeshGeometry& mesh, float x, float z)
{
    for (const StaticMeshVertex& vertex : mesh.Vertices)
        if (vertex.Normal.Y > 0.5f && (vertex.Position - Vec3d(x, kSlab.Rise, z)).SqrMagnitude() < 1.0e-6f)
            return &vertex;
    return nullptr;
}
} // namespace

TEST(FluidSolidGeometry, IsWhatTheSlabCollidesAsWithEveryFaceTurnedOut)
{
    FluidSolidTile tile;
    tile.Set(5, 5, 255);
    tile.Set(6, 5, 200);
    const MeshGeometry mesh = FluidSolidGeometry(tile, kSlab, Vec2d(0.0f, 0.0f));
    EXPECT_TRUE(ValidateMeshGeometry(mesh).IsValid());
    EXPECT_EQ(mesh.Indices.size(), SurfaceOf(FluidSolidSlabOf(tile, kSlab)).Indices.size());
    EXPECT_NEAR(mesh.LocalBounds.Max.Y, kSlab.Rise, 1.0e-5f);
    EXPECT_NEAR(mesh.LocalBounds.Min.Y, kSlab.Rise - kSlab.Thickness, 1.0e-5f);
    const Vec3d middle = mesh.LocalBounds.Center();
    for (const StaticMeshVertex& vertex : mesh.Vertices)
        EXPECT_GT(vertex.Normal.Dot(vertex.Position - middle), 0.0f);
}

TEST(FluidSolidGeometry, ACornerOnlyJustSolidLeavesNoFaceWithoutADirection)
{
    FluidSolidTile tile;
    tile.Set(5, 5, 255);
    tile.Set(6, 5, kFluidSolidFrom);
    EXPECT_TRUE(ValidateMeshGeometry(FluidSolidGeometry(tile, kSlab, Vec2d(0.0f, 0.0f))).IsValid());

    FluidSolidTile alone;
    alone.Set(5, 5, kFluidSolidFrom);
    EXPECT_TRUE(FluidSolidGeometry(alone, kSlab, Vec2d(0.0f, 0.0f)).Vertices.empty());
    EXPECT_TRUE(FluidSolidGeometry(FluidSolidTile{}, kSlab, Vec2d(0.0f, 0.0f)).Vertices.empty());
}

TEST(FluidSolidGeometry, ThePictureGoesOnOverTheNextTile)
{
    const MeshGeometry one = FluidSolidGeometry(FullTile(), kSlab, Vec2d(0.0f, 3.0f));
    const MeshGeometry next = FluidSolidGeometry(FullTile(), kSlab, Vec2d(kFluidSolidTileMetres, 3.0f));
    const StaticMeshVertex* end = TopVertexAt(one, kFluidSolidTileMetres, 1.0f);
    const StaticMeshVertex* start = TopVertexAt(next, 0.0f, 1.0f);
    ASSERT_NE(end, nullptr);
    ASSERT_NE(start, nullptr);
    EXPECT_NEAR(end->Uv0.X, start->Uv0.X, 1.0e-4f);
    EXPECT_NEAR(end->Uv0.Y, start->Uv0.Y, 1.0e-4f);
}

TEST(FluidSolidChanges, NamesATileOnceForEachChangeAndOnceWhenItGoes)
{
    World world;
    world.RegisterComponent<FluidSolid>();
    world.RegisterComponent<FluidSolidTile>();
    StoragePartitionSet all;
    all.Add(StoragePartitionId::Default());
    const EntityId tile = world.CreateEntity();
    world.AddComponent<FluidSolid>(tile, kSlab);
    world.AddComponent<FluidSolidTile>(tile, FullTile());

    FluidSolidChanges changes;
    changes.Find(world, all);
    ASSERT_EQ(changes.Changed().size(), 1u);
    EXPECT_EQ(changes.Changed()[0], tile);
    changes.Find(world, all);
    EXPECT_TRUE(changes.Changed().empty());
    world.TryGet<FluidSolidTile>(tile)->Set(3, 3, 9);
    changes.Find(world, all);
    EXPECT_EQ(changes.Changed().size(), 1u);
    EXPECT_TRUE(changes.Gone().empty());
    world.TryGet<FluidSolidTile>(tile)->Set(9, 9, 200);
    changes.Find(world, all);
    EXPECT_TRUE(changes.Changed().empty()) << "no edge of the slab is there";

    world.DestroyEntity(tile);
    changes.Find(world, all);
    EXPECT_TRUE(changes.Changed().empty());
    ASSERT_EQ(changes.Gone().size(), 1u);
    EXPECT_EQ(changes.Gone()[0], tile);
    changes.Find(world, all);
    EXPECT_TRUE(changes.Gone().empty());
}
