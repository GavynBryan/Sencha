// End-to-end: an authored brush becomes walkable collision with zero collision
// authoring. Cook a brush level -> collision cells in the .smap + per-cell .scol
// blobs -> LoadZoneCollision spawns static colliders -> RigidBodyBinding makes
// static bodies -> a downward ray hits the cooked brush. Headless: no
// AssetSystem, no graphics.

#include "document/BrushComponents.h"
#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"

#include <algorithm>
#include <core/assets/AssetRef.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/RigidBodyBinding.h>
#include <physics/PhysicsWorld.h>
#include <physics/ZoneCollisionLoader.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{
namespace fs = std::filesystem;

// 16x16 grayscale checker PNG (the CubeDemo fixture, embedded).
constexpr uint8_t kCheckerPng[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x91, 0x68, 0x36, 0x00, 0x00, 0x00,
    0x20, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0xF8, 0x8F, 0x04, 0x16,
    0x20, 0x01, 0x5C, 0xE2, 0x0C, 0x83, 0x50, 0x03, 0x31, 0x8A, 0x90, 0xC5,
    0x07, 0xA3, 0x86, 0xD1, 0x78, 0x18, 0x14, 0x1A, 0x00, 0x6E, 0xE7, 0x6E,
    0x9F, 0x05, 0xEC, 0xA4, 0x18, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E,
    0x44, 0xAE, 0x42, 0x60, 0x82,
};

class BrushCollisionCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_brushcol_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        fs::create_directories(Root);
        const fs::path material = Root / "materials/dev/gray.smat";
        fs::create_directories(material.parent_path());
        std::ofstream(material, std::ios::trunc) << "{}";
    }
    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    fs::path AuthorOneBrushLevel()
    {
        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
        const fs::path levelPath = Root / "levels/test.json";
        fs::create_directories(levelPath.parent_path());
        EXPECT_TRUE(doc.SaveAs(levelPath.generic_string()));
        return levelPath;
    }

    // A brush level whose default material references a source PNG, so the cook
    // has a referenced-asset import to publish.
    fs::path AuthorTexturedLevel(std::string_view stem)
    {
        const fs::path checkerMat = Root / "materials/dev/checker.smat";
        std::ofstream(checkerMat, std::ios::trunc)
            << R"({"version":1,"base_color_texture":"asset://textures/dev/checker.png"})";
        const fs::path checkerPng = Root / "textures/dev/checker.png";
        fs::create_directories(checkerPng.parent_path());
        {
            std::ofstream png(checkerPng, std::ios::binary | std::ios::trunc);
            png.write(reinterpret_cast<const char*>(kCheckerPng), sizeof(kCheckerPng));
        }

        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(
            AssetRef{ AssetType::Material, "asset://materials/dev/checker.smat" });
        doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
        const fs::path levelPath = Root / "levels" / (std::string(stem) + ".json");
        fs::create_directories(levelPath.parent_path());
        EXPECT_TRUE(doc.SaveAs(levelPath.generic_string()));
        return levelPath;
    }

    fs::path Root;
    LoggingProvider Logging;
};
} // namespace

TEST_F(BrushCollisionCookTest, BrushBecomesWalkableCollision)
{
    const fs::path levelPath = AuthorOneBrushLevel();
    const DocumentCookResult result = CookDocument(levelPath, Root, /*cellSize*/ 16.0);
    ASSERT_TRUE(result.Success) << result.Error;

    // The cooked .smap carries one collision cell whose .scol blob is non-empty.
    const fs::path smapPath = Root / ".cooked/levels/test.smap";
    ASSERT_TRUE(fs::exists(smapPath));
    SmapContents metadata;
    SmapError metadataError;
    ASSERT_TRUE(ReadSmapMetadataFile(smapPath, metadata, &metadataError))
        << metadataError.Message;
    ASSERT_EQ(metadata.Collision.size(), 1u);
    EXPECT_GT(fs::file_size(Root / ".cooked" / metadata.Collision[0].BlobPath), 0u);

    // Runtime: load the cooked collision and bind it to a world.
    PhysicsWorld world;
    CollisionShapeCache cache;
    world.SetShapeCache(&cache);

    World ecs;
    ecs.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(ecs);

    const int loaded = LoadZoneCollision(
        ecs, cache, metadata.Collision, (Root / ".cooked").generic_string());
    EXPECT_EQ(loaded, 1);
    EXPECT_EQ(cache.Count(), 1u);

    // The collider entity becomes a static body, and the brush is there to hit.
    RigidBodyBinding scene(world);
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    scene.SyncToPhysics(ecs, partitions);
    EXPECT_EQ(scene.BodyCount(), 1u);

    PhysicsQueries queries(world);
    const RaycastHit hit = queries.Raycast(Vec3d(0.0f, 50.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 100.0f);
    EXPECT_TRUE(hit.Hit); // the cooked brush collision is solid and positioned
}

// Flat floor laid in four brushes, two to a cook cell. A ball rolled along it
// crosses a seam inside a cell and one between cells, and rolls as it would on
// one slab.
TEST_F(BrushCollisionCookTest, ABallRollsFlatAcrossBrushAndCellSeams)
{
    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    for (const float x : { 1.0f, 3.0f, 5.0f, 7.0f })
        doc.GetScene().CreateBrush(Vec3d{ x, -0.5f, 2.0f }, Vec3d{ 1.0f, 0.5f, 1.5f });
    const fs::path levelPath = Root / "levels/floor.json";
    fs::create_directories(levelPath.parent_path());
    ASSERT_TRUE(doc.SaveAs(levelPath.generic_string()));
    const DocumentCookResult result = CookDocument(levelPath, Root, /*cellSize*/ 4.0);
    ASSERT_TRUE(result.Success) << result.Error;
    SmapContents metadata;
    SmapError error;
    ASSERT_TRUE(ReadSmapMetadataFile(Root / ".cooked/levels/floor.smap", metadata, &error)) << error.Message;
    ASSERT_EQ(metadata.Collision.size(), 2u);

    PhysicsWorld world;
    CollisionShapeCache cache;
    world.SetShapeCache(&cache);
    World ecs;
    ecs.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(ecs);
    EXPECT_EQ(LoadZoneCollision(ecs, cache, metadata.Collision, (Root / ".cooked").generic_string()), 2);
    EXPECT_EQ(cache.Count(), 1u) << "the cells are one shape";
    RigidBodyBinding scene(world);
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    scene.SyncToPhysics(ecs, partitions);
    ASSERT_EQ(scene.BodyCount(), 1u);

    constexpr float radius = 0.15f;
    BodyDesc ball;
    ball.Shape = CollisionShape::MakeSphere(radius);
    ball.Motion = BodyMotion::Dynamic;
    ball.Layer = CollisionLayer::Moving;
    ball.Position = { 0.5f, radius, 2.2f };
    const PhysicsBodyId id = world.AddBody(ball);
    world.SetLinearVelocity(id, { 6, 0, 0 });
    float highest = 0.0f, farthest = 0.0f;
    for (int tick = 0; tick < 120 && farthest < 7.0f; ++tick)
    {
        world.Step(1.0f / 60.0f);
        const Vec3d at = world.GetBodyTransform(id).Position;
        highest = std::max(highest, at.Y);
        farthest = at.X;
    }
    EXPECT_GE(farthest, 6.5f) << "past every seam";
    EXPECT_LT(highest, radius + 1e-3f) << "the ball hopped";
}

// A material that references a source PNG: the cook must produce a runtime .stex
// and the COOK=OFF registration must bind it under the source virtual path so the
// material's asset://...png reference resolves at load.
TEST_F(BrushCollisionCookTest, MaterialTextureCooksAndRegistersUnderSourcePath)
{
    const fs::path checkerMat = Root / "materials/dev/checker.smat";
    std::ofstream(checkerMat, std::ios::trunc)
        << R"({"version":1,"base_color_texture":"asset://textures/dev/checker.png"})";
    const fs::path checkerPng = Root / "textures/dev/checker.png";
    fs::create_directories(checkerPng.parent_path());
    {
        std::ofstream png(checkerPng, std::ios::binary | std::ios::trunc);
        png.write(reinterpret_cast<const char*>(kCheckerPng), sizeof(kCheckerPng));
    }

    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/checker.smat" });
    doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    const fs::path levelPath = Root / "levels/textured.json";
    fs::create_directories(levelPath.parent_path());
    ASSERT_TRUE(doc.SaveAs(levelPath.generic_string()));

    const DocumentCookResult result = CookDocument(levelPath, Root, /*cellSize*/ 16.0);
    ASSERT_TRUE(result.Success) << result.Error;

    // The cook cooked the source PNG into a runtime .stex under .cooked/ (the
    // artifact keeps the source path and appends .stex; the virtual path stays
    // asset://...png).
    EXPECT_TRUE(fs::exists(Root / ".cooked/textures/dev/checker.png.stex"));

    // A COOK=OFF player mounts cooked content: the physical scan keys the meshes,
    // RegisterCookedAssets adds the texture under its source virtual path.
    LoggingProvider logging;
    AssetRegistry registry(logging);
    ScanAssetsDirectory((Root / ".cooked").generic_string(), registry,
                        BuiltinAssetKindRegistry());
    EXPECT_GE(RegisterCookedAssets(Root.generic_string(), registry), 1);

    const AssetRecord* texture = registry.FindByPath("asset://textures/dev/checker.png");
    ASSERT_NE(texture, nullptr);
    EXPECT_EQ(texture->Type, AssetType::Texture);
    EXPECT_TRUE(fs::exists(texture->FilePath));
}

// Characterization: a cook that fails at publication leaves the active cooked
// tree and index exactly as they were. Referenced-asset imports stage through
// the document transaction, so a rolled-back cook publishes none of them.
TEST_F(BrushCollisionCookTest, FailedPublicationLeavesImportedAssetsAndIndexUntouched)
{
    const fs::path levelPath = AuthorTexturedLevel("failing");

    // Sabotage the commit: a read-only .cooked/levels blocks every rename into
    // it, so the transaction stages everything then rolls back at commit. All
    // cook output (including the texture import) stages elsewhere first, so the
    // cook reaches commit before failing.
    const fs::path cookedLevels = Root / ".cooked/levels";
    fs::create_directories(cookedLevels);
    fs::permissions(cookedLevels, fs::perms::owner_read | fs::perms::owner_exec,
                    fs::perm_options::replace);

    const DocumentCookResult result = CookDocument(levelPath, Root, /*cellSize*/ 16.0);

    // Restore before asserting so TearDown can clean up regardless of outcome.
    fs::permissions(cookedLevels, fs::perms::owner_all, fs::perm_options::replace);

    EXPECT_FALSE(result.Success);
    EXPECT_FALSE(fs::exists(Root / ".cooked/textures/dev/checker.png.stex"))
        << "a failed cook must not publish the referenced-texture import";
    EXPECT_FALSE(fs::exists(Root / ".cooked/index.json"))
        << "a failed cook must not mutate the active cooked index";
}

// Referenced-asset freshness runs before the whole-document fast path: a missing
// or stale referenced artifact defeats the cache hit and is re-published.
TEST_F(BrushCollisionCookTest, FullCacheHitRefreshesMissingReferencedArtifact)
{
    const fs::path levelPath = AuthorTexturedLevel("cached");
    const fs::path stex = Root / ".cooked/textures/dev/checker.png.stex";

    ASSERT_TRUE(CookDocument(levelPath, Root, /*cellSize*/ 16.0).Success);
    ASSERT_TRUE(fs::exists(stex));

    // Remove the cooked referenced artifact; every other input is unchanged, so
    // the second cook takes the whole-document cache hit.
    fs::remove(stex);

    const DocumentCookResult second = CookDocument(levelPath, Root, /*cellSize*/ 16.0);
    ASSERT_TRUE(second.Success) << second.Error;
    EXPECT_TRUE(fs::exists(stex))
        << "the recook should restore the missing referenced artifact";
}

// A brush hidden in game still collides and draws nothing; a brush that does
// not collide is walked through, onto the floor under it.
TEST_F(BrushCollisionCookTest, AnInvisibleBrushCollidesAndANonCollidingOneIsWalkedThrough)
{
    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    EditorScene& scene = doc.GetScene();
    World& components = scene.GetRegistry().Components;
    scene.CreateBrush(Vec3d{ 0, -0.5f, 0 }, Vec3d{ 4, 0.5f, 4 });
    BrushCookSettings clip;
    clip.VisibleInGame = false;
    components.AddComponent(scene.CreateBrush(Vec3d{ -2, 1, 0 }, Vec3d{ 1, 1, 1 }), clip);
    BrushCookSettings ghost;
    ghost.Collision = BrushCollision::None;
    components.AddComponent(scene.CreateBrush(Vec3d{ 2, 1, 0 }, Vec3d{ 1, 1, 1 }), ghost);
    const fs::path levelPath = Root / "levels/streams.json";
    fs::create_directories(levelPath.parent_path());
    ASSERT_TRUE(doc.SaveAs(levelPath.generic_string()));
    const DocumentCookResult result = CookDocument(levelPath, Root, /*cellSize*/ 16.0);
    ASSERT_TRUE(result.Success) << result.Error;

    SmapContents metadata;
    SmapError error;
    ASSERT_TRUE(ReadSmapMetadataFile(Root / ".cooked/levels/streams.smap", metadata, &error)) << error.Message;
    PhysicsWorld world;
    CollisionShapeCache cache;
    world.SetShapeCache(&cache);
    World ecs;
    ecs.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(ecs);
    ASSERT_GT(LoadZoneCollision(ecs, cache, metadata.Collision, (Root / ".cooked").generic_string()), 0);
    RigidBodyBinding bodies(world);
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    bodies.SyncToPhysics(ecs, partitions);

    const PhysicsQueries queries(world);
    const RaycastHit onClip = queries.Raycast(Vec3d(-2.0f, 10.0f, 0.3f), Vec3d(0.0f, -1.0f, 0.0f), 20.0f);
    ASSERT_TRUE(onClip.Hit);
    EXPECT_NEAR(onClip.Point.Y, 2.0f, 1e-3f);
    const RaycastHit throughGhost = queries.Raycast(Vec3d(2.0f, 10.0f, 0.3f), Vec3d(0.0f, -1.0f, 0.0f), 20.0f);
    ASSERT_TRUE(throughGhost.Hit);
    EXPECT_NEAR(throughGhost.Point.Y, 0.0f, 1e-3f);
}

TEST_F(BrushCollisionCookTest, ALevelOfOnlyHiddenBrushesCooksCollisionAndNoMesh)
{
    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    BrushCookSettings clip;
    clip.VisibleInGame = false;
    doc.GetScene().GetRegistry().Components.AddComponent(doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 }), clip);
    const fs::path levelPath = Root / "levels/clip.json";
    fs::create_directories(levelPath.parent_path());
    ASSERT_TRUE(doc.SaveAs(levelPath.generic_string()));
    const DocumentCookResult result = CookDocument(levelPath, Root, /*cellSize*/ 16.0);
    ASSERT_TRUE(result.Success) << result.Error;

    SmapContents metadata;
    SmapError error;
    ASSERT_TRUE(ReadSmapMetadataFile(Root / ".cooked/levels/clip.smap", metadata, &error)) << error.Message;
    EXPECT_EQ(metadata.Collision.size(), 1u);
    std::size_t meshes = 0;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Root / ".cooked"))
        meshes += entry.path().extension() == ".smesh" ? 1 : 0;
    EXPECT_EQ(meshes, 0u);
}
