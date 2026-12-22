// End-to-end: an authored brush becomes walkable collision with zero collision
// authoring. Cook a brush level -> one .scol blob the .smap names ->
// AttachZoneCollision spawns a static collider -> RigidBodyBinding makes its body
// -> a downward ray hits the cooked brush. Headless: no
// AssetSystem, no graphics.

#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"

#include <algorithm>
#include <assets/cook/BrushClustering.h>
#include <assets/cook/BrushGeometryCook.h>
#include <assets/cook/StaticCollisionGeometry.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRef.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/RigidBodyBinding.h>
#include <physics/PhysicsWorld.h>
#include <physics/CollisionFile.h>
#include <physics/ZoneCollision.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <world/scene/SmapFormat.h>
#include <world/transform/TransformComponents.h>

#include "../support/ReadBytes.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <vector>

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

    // A level of opaque brushes, for `author` to fill.
    template <typename Author>
    void CookLevel(std::string_view stem, double cellSize, Author author)
    {
        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        author(doc.GetScene());
        const fs::path levelPath = Root / "levels" / (std::string(stem) + ".json");
        fs::create_directories(levelPath.parent_path());
        ASSERT_TRUE(doc.SaveAs(levelPath.generic_string()));
        const DocumentCookResult result = CookDocument(levelPath, Root, cellSize);
        ASSERT_TRUE(result.Success) << result.Error;
        Diagnostics = result.Diagnostics;
    }

    void Material(std::string_view name, std::string_view json)
    {
        std::ofstream(Root / "materials/dev" / (std::string(name) + ".smat"), std::ios::trunc) << json;
    }

    static void PlaceBox(EditorScene& scene, float x, std::string_view material)
    {
        BrushMesh mesh = BrushOps::MakeBox({ 1, 1, 1 });
        for (BrushFace& face : mesh.Faces)
            face.Material.Material =
                AssetRef{ AssetType::Material, "asset://materials/dev/" + std::string(material) + ".smat" };
        (void)scene.CreateBrushFromMesh(Transform3f::Translation({ x, 0, 0 }), std::move(mesh));
    }

    SmapContents Metadata(std::string_view stem)
    {
        SmapContents metadata;
        SmapError error;
        EXPECT_TRUE(ReadSmapMetadata(ReadBytes(Root / ".cooked/levels" / (std::string(stem) + ".smap")), metadata, &error))
            << error.Message;
        return metadata;
    }

    fs::path Root;
    std::vector<CookDiagnostic> Diagnostics; // of the last cook
    LoggingProvider Logging;
};

// A cooked level's collision as the game loads it, in a simulation to move bodies in.
class LoadedCollision
{
public:
    LoadedCollision(const SmapContents& metadata, const fs::path& root)
    {
        Simulation.SetShapeCache(&Shapes);
        Entities.RegisterComponent<LocalTransform>();
        RegisterPhysicsComponents(Entities);
        auto& tags = Entities.AddResource<GameplayTagRegistry>();
        Metal = *tags.RegisterTag("surface.metal");
        Wood = *tags.RegisterTag("surface.wood");
        const SmapCollision& placed = *metadata.Sidecars.Collision;
        std::vector<std::byte> shape;
        std::string error;
        EXPECT_TRUE(DecodeCollisionFile(ReadBytes(root / ".cooked" / ContentRelativePath(placed.Shape.Path)), shape, &error))
            << error;
        Placed = AttachZoneCollision(Entities, Shapes, placed, shape, Logging.GetLogger<LoadedCollision>(),
                                     StoragePartitionId::Default());
        EXPECT_TRUE(Placed.Collider.IsValid());
        StoragePartitionSet partitions;
        partitions.Add(StoragePartitionId::Default());
        Bodies.SyncToPhysics(Entities, partitions, kDt);
        EXPECT_EQ(Bodies.BodyCount(), 1u) << "a zone is one body";
    }

    PhysicsBodyId Throw(const CollisionShape& shape, Vec3d from, Vec3d velocity, Quatf turned = Quatf::Identity(),
                        const Vec3d& centerOfMassOffset = Vec3d::Zero())
    {
        BodyDesc body;
        body.Shape = shape;
        body.CenterOfMassOffset = centerOfMassOffset;
        body.Motion = BodyMotion::Dynamic;
        body.Layer = CollisionLayer::Moving;
        body.Position = from;
        body.Rotation = turned;
        const PhysicsBodyId id = Simulation.AddBody(body);
        Simulation.SetLinearVelocity(id, velocity);
        return id;
    }

    Vec3d Tick(PhysicsBodyId body)
    {
        Simulation.Step(kDt);
        return Simulation.GetBodyTransform(body).Position;
    }

    // What the ground is made of straight below.
    GameplayTagId Below(float x) const
    {
        return PhysicsQueries(Simulation).Raycast({ x, 50, 0 }, { 0, -1, 0 }, 100.0f).SurfaceKind;
    }

    static constexpr float kDt = 1.0f / 60.0f;
    LoggingProvider Logging;
    GameplayTagId Metal;
    GameplayTagId Wood;
    PhysicsWorld Simulation;
    CollisionShapeCache Shapes;
    ZoneCollision Placed;
    World Entities;
    RigidBodyBinding Bodies{ Simulation };
};

// Rolls `shape`, lying along Z, along +X at 6 m/s until it has passed `to`; how high its centre got.
float HighestRolling(LoadedCollision& level, const CollisionShape& shape, Vec3d from, float to,
                     const Vec3d& centerOfMassOffset)
{
    const Quatf lying = Quatf::FromAxisAngle(Vec3d{ 1, 0, 0 }, std::numbers::pi_v<float> / 2);
    const PhysicsBodyId ball = level.Throw(shape, from, { 6, 0, 0 }, lying, centerOfMassOffset);
    float highest = 0.0f, reached = from.X;
    for (int tick = 0; tick < 180 && reached < to; ++tick)
    {
        const Vec3d at = level.Tick(ball);
        highest = std::max(highest, at.Y);
        reached = at.X;
    }
    EXPECT_GE(reached, to) << "past every seam";
    return highest;
}
} // namespace

TEST_F(BrushCollisionCookTest, WhatIsStruckIsMadeOfWhatItsMaterialSays)
{
    Material("metal", R"({ "version": 2, "surface": "surface.metal" })");
    Material("wood", R"({ "version": 2, "surface": "surface.wood" })");
    Material("lost", R"({ "version": 2, "surface": "surface.nobody_declared" })");
    const auto author = [](EditorScene& scene) {
        PlaceBox(scene, 0.0f, "metal");
        PlaceBox(scene, 4.0f, "wood");
        PlaceBox(scene, 8.0f, "gray");
        PlaceBox(scene, 12.0f, "lost");
    };
    CookLevel("made_of", 16.0, author);
    {
        const LoadedCollision level(Metadata("made_of"), Root);
        EXPECT_EQ(level.Below(0.0f), level.Metal);
        EXPECT_EQ(level.Below(4.0f), level.Wood);
        EXPECT_EQ(level.Below(8.0f), GameplayTagId{}) << "its material names none";
        EXPECT_EQ(level.Below(12.0f), GameplayTagId{}) << "nothing declares the tag it names";
    }

    Material("wood", R"({ "version": 2, "surface": "surface.metal" })");
    CookLevel("made_of", 16.0, author);
    const LoadedCollision recooked(Metadata("made_of"), Root);
    EXPECT_EQ(recooked.Below(4.0f), recooked.Metal) << "a material changed alone cooks the level again";
}

TEST_F(BrushCollisionCookTest, ALevelThatNamesNoSurfaceCarriesNone)
{
    CookLevel("plain", 16.0, [](EditorScene& scene) { PlaceBox(scene, 0.0f, "gray"); });
    EXPECT_TRUE(Metadata("plain").Sidecars.Collision->Surfaces.empty());
}

TEST_F(BrushCollisionCookTest, ALevelOfTooManySurfacesSaysWhichItLeavesOut)
{
    CookLevel("many", 256.0, [this](EditorScene& scene) {
        for (std::size_t i = 0; i < kMaxSurfacesOfMesh; ++i)
        {
            const std::string name = "m" + std::to_string(i);
            Material(name, R"({ "version": 2, "surface": "surface.)" + name + "\" }");
            PlaceBox(scene, 4.0f * static_cast<float>(i), name);
        }
    });
    EXPECT_EQ(std::ranges::count(Diagnostics, "collision.surfaces.too_many", &CookDiagnostic::Rule), 1);
    EXPECT_EQ(Metadata("many").Sidecars.Collision->Surfaces.size(), kMaxSurfacesOfMesh);
}

TEST(StaticCollisionSurfaces, PastTheMostAMeshCanNameTheRestAreLeftOutAndListed)
{
    SurfaceByMaterialPath surfaces;
    std::vector<CookBrushGeometry> brushes(1);
    for (std::size_t i = 0; i < kMaxSurfacesOfMesh; ++i)
    {
        const std::string name = std::to_string(i);
        surfaces[name] = "surface." + name;
        CookFace face;
        face.Material.Path = name;
        face.Triangles.resize(6);
        brushes.front().Faces.push_back(face);
    }
    brushes.front().Faces.pop_back();
    const StaticCollisionGeometry full = CollectStaticCollisionGeometry(brushes, surfaces);
    EXPECT_EQ(full.Surfaces.size(), kMaxSurfacesOfMesh) << "the first is none";
    EXPECT_TRUE(full.SurfacesLeftOut.empty());
    ASSERT_EQ(full.TriangleSurfaces.size(), 2 * (kMaxSurfacesOfMesh - 1));
    EXPECT_EQ(full.Surfaces[full.TriangleSurfaces.back()], "surface." + std::to_string(kMaxSurfacesOfMesh - 2));

    CookFace past;
    past.Material.Path = std::to_string(kMaxSurfacesOfMesh - 1);
    past.Triangles.resize(3);
    brushes.front().Faces.insert(brushes.front().Faces.end(), 2, past);
    const StaticCollisionGeometry over = CollectStaticCollisionGeometry(brushes, surfaces);
    EXPECT_EQ(over.TriangleSurfaces.back(), 0u);
    EXPECT_EQ(over.SurfacesLeftOut, std::vector<std::string>{ surfaces[past.Material.Path] });
}

TEST_F(BrushCollisionCookTest, BrushBecomesWalkableCollision)
{
    CookLevel("test", 16.0, [](EditorScene& scene) { scene.CreateBrush(Vec3d{ 0, 0, 0 }); });
    const SmapContents metadata = Metadata("test");
    ASSERT_TRUE(metadata.Sidecars.Collision.has_value());
    const AssetRef& shape = metadata.Sidecars.Collision->Shape;
    EXPECT_EQ(shape.Path, "asset://levels/test/collision.scol");
    EXPECT_EQ(shape.Id, AssetIdOfPath(shape.Path));

    LoadedCollision level(metadata, Root);
    const PhysicsQueries queries(level.Simulation);
    const RaycastHit hit = queries.Raycast(Vec3d(0.0f, 50.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 100.0f);
    EXPECT_TRUE(hit.Hit); // the cooked brush collision is solid and positioned
}

// Flat floors laid in four brushes, two to a cook cell. A ball or a barrel rolled along one
// crosses a seam inside a cell and one between cells, and rolls as it would on
// one slab, whatever the brushes collide as and however far out the level is.
TEST_F(BrushCollisionCookTest, ARoundBodyRollsFlatAcrossBrushAndCellSeams)
{
    for (const BrushCollision shape : { BrushCollision::AsDrawn, BrushCollision::Box, BrushCollision::Hull })
        for (const float out : { 0.0f, 1003.3f })
        {
            SCOPED_TRACE(testing::Message() << static_cast<int>(shape) << " at " << out);
            ASSERT_NO_FATAL_FAILURE(CookLevel("floor", 4.0, [&](EditorScene& scene) {
                for (const float x : { 1.0f, 3.0f, 5.0f, 7.0f })
                {
                    BrushCookSettings settings;
                    settings.Collision = shape;
                    scene.GetRegistry().Components.AddComponent(
                        scene.CreateBrush(Vec3d{ out + x, -0.5f, 2.0f }, Vec3d{ 1.0f, 0.5f, 1.5f }), settings);
                }
            }));
            LoadedCollision level(Metadata("floor"), Root);
            constexpr float radius = 0.15f;
            for (const CollisionShape& roller :
                 { CollisionShape::MakeSphere(radius), CollisionShape::MakeCapsule(radius, 0.3f) })
                // Further off its middle than a millimetre, the weight of one this fast lifts it off a slab too.
                for (const float lopsided : { 0.0f, 1.0e-3f })
                    EXPECT_LT(HighestRolling(level, roller, { out + 0.5f, radius, 2.2f }, out + 6.5f,
                                             Vec3d(lopsided, 0.0f, 0.0f)),
                              radius + 1.5e-3f)
                        << "it hopped, its weight " << lopsided << " m off its middle";
        }
}

// Fast enough to be swept, skimming the floor across the seam of two cells.
TEST_F(BrushCollisionCookTest, ASweptBallSkimsOverACellSeam)
{
    ASSERT_NO_FATAL_FAILURE(CookLevel("skim", 16.0, [](EditorScene& scene) {
        for (const float x : { 8.0f, 24.0f })
            scene.CreateBrush(Vec3d{ x, -0.5f, 8.0f }, Vec3d{ 8.0f, 0.5f, 8.0f });
    }));
    LoadedCollision level(Metadata("skim"), Root);
    const PhysicsBodyId ball = level.Throw(CollisionShape::MakeSphere(0.1f), { 10.0f, 0.12f, 8.3f }, { 60, -2, 0 });
    Vec3d at;
    for (int tick = 0; tick < 18; ++tick)
    {
        at = level.Tick(ball);
        ASSERT_LT(at.Y, 0.125f) << tick << ": thrown up at " << at.X;
    }
    EXPECT_GT(at.X, 24.0f) << "stopped short";
}

// Pushed into the corner of a room at many angles, hard enough to press past the corner's edge.
TEST_F(BrushCollisionCookTest, ABoxPushedIntoAnInnerCornerStaysInTheRoom)
{
    ASSERT_NO_FATAL_FAILURE(CookLevel("corner", 16.0, [](EditorScene& scene) {
        scene.CreateBrush(Vec3d{ 0, -0.5f, 0 }, Vec3d{ 5, 0.5f, 5 });
        scene.CreateBrush(Vec3d{ 4.5f, 1.5f, 0 }, Vec3d{ 0.5f, 1.5f, 5 });
        scene.CreateBrush(Vec3d{ 0, 1.5f, 4.5f }, Vec3d{ 4, 1.5f, 0.5f });
    }));
    LoadedCollision level(Metadata("corner"), Root);
    for (const float speed : { 5.5f, 6.5f, 7.0f, 8.0f })
        for (float angle = 0.05f; angle < 1.5f; angle += 0.0763f)
        {
            SCOPED_TRACE(testing::Message() << speed << " m/s at " << angle);
            const PhysicsBodyId box =
                level.Throw(CollisionShape::MakeBox({ 0.15f, 0.15f, 0.15f }), { 1.0f, 0.8f, 1.0f }, {});
            for (int tick = 0; tick < 150; ++tick)
            {
                const float fall = level.Simulation.GetLinearVelocity(box).Y;
                level.Simulation.SetLinearVelocity(box, { speed * std::cos(angle), fall, speed * std::sin(angle) });
                const Vec3d at = level.Tick(box);
                ASSERT_LT(std::max(at.X, at.Z), 4.0f) << tick;
            }
            level.Simulation.RemoveBody(box);
        }
}

// A wall standing on a floor, and a stub of a wall, 0.3 m deep, standing out of a
// long one: what slides along the long wall stops at the stub.
TEST_F(BrushCollisionCookTest, WhatSlidesAlongALongWallStopsAtAStubOfAnother)
{
    ASSERT_NO_FATAL_FAILURE(CookLevel("stub", 16.0, [](EditorScene& scene) {
        scene.CreateBrush(Vec3d{ 0, -0.5f, 0 }, Vec3d{ 10, 0.5f, 10 });
        scene.CreateBrush(Vec3d{ 0, 1.5f, -4.5f }, Vec3d{ 10, 1.5f, 0.5f });
        scene.CreateBrush(Vec3d{ 5.1f, 1.5f, -3.85f }, Vec3d{ 0.1f, 1.5f, 0.15f });
    }));
    LoadedCollision level(Metadata("stub"), Root);
    constexpr float half = 0.15f;
    const PhysicsBodyId box = level.Throw(CollisionShape::MakeBox(Vec3d{ half, half, half }),
                                          { 0.0f, half, -4.0f + half }, { 0, 0, 0 });
    for (int tick = 0; tick < 240; ++tick)
    {
        level.Simulation.SetLinearVelocity(box, { 3, 0, -3 });
        const Vec3d at = level.Tick(box);
        ASSERT_LT(at.X, 5.0f) << tick;
        ASSERT_GT(at.Z, -4.0f) << tick;
    }
    EXPECT_GT(level.Simulation.GetBodyTransform(box).Position.X, 4.5f) << "it slid to the stub";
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
    EXPECT_TRUE(fs::exists(LooseFileOf(*texture)));
}

// Characterization: a cook that fails at publication leaves the active cooked
// tree and index exactly as they were. Referenced-asset imports stage through
// the document transaction, so a rolled-back cook publishes none of them.
TEST_F(BrushCollisionCookTest, FailedPublicationLeavesImportedAssetsAndIndexUntouched)
{
    const fs::path levelPath = AuthorTexturedLevel("failing");

    // A file where the cooked levels belong blocks every rename into it. All cook
    // output stages elsewhere first, so only the commit fails.
    fs::create_directories(Root / ".cooked");
    std::ofstream(Root / ".cooked/levels") << "not a directory";

    const DocumentCookResult result = CookDocument(levelPath, Root, /*cellSize*/ 16.0);

    EXPECT_FALSE(result.Success);
    EXPECT_NE(result.Error.find("could not publish cook artifact"), std::string::npos) << result.Error;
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
    ASSERT_NO_FATAL_FAILURE(CookLevel("streams", 16.0, [](EditorScene& scene) {
        World& components = scene.GetRegistry().Components;
        scene.CreateBrush(Vec3d{ 0, -0.5f, 0 }, Vec3d{ 4, 0.5f, 4 });
        BrushCookSettings clip;
        clip.VisibleInGame = false;
        components.AddComponent(scene.CreateBrush(Vec3d{ -2, 1, 0 }, Vec3d{ 1, 1, 1 }), clip);
        BrushCookSettings ghost;
        ghost.Collision = BrushCollision::None;
        components.AddComponent(scene.CreateBrush(Vec3d{ 2, 1, 0 }, Vec3d{ 1, 1, 1 }), ghost);
    }));
    LoadedCollision level(Metadata("streams"), Root);
    const PhysicsQueries queries(level.Simulation);
    const RaycastHit onClip = queries.Raycast(Vec3d(-2.0f, 10.0f, 0.3f), Vec3d(0.0f, -1.0f, 0.0f), 20.0f);
    ASSERT_TRUE(onClip.Hit);
    EXPECT_NEAR(onClip.Point.Y, 2.0f, 1e-3f);
    const RaycastHit throughGhost = queries.Raycast(Vec3d(2.0f, 10.0f, 0.3f), Vec3d(0.0f, -1.0f, 0.0f), 20.0f);
    ASSERT_TRUE(throughGhost.Hit);
    EXPECT_NEAR(throughGhost.Point.Y, 0.0f, 1e-3f);
}

TEST_F(BrushCollisionCookTest, ALevelOfOnlyHiddenBrushesCooksCollisionAndNoMesh)
{
    ASSERT_NO_FATAL_FAILURE(CookLevel("clip", 16.0, [](EditorScene& scene) {
        BrushCookSettings clip;
        clip.VisibleInGame = false;
        scene.GetRegistry().Components.AddComponent(scene.CreateBrush(Vec3d{ 0, 0, 0 }), clip);
    }));
    EXPECT_TRUE(Metadata("clip").Sidecars.Collision.has_value());
    std::size_t meshes = 0;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Root / ".cooked"))
        meshes += entry.path().extension() == ".smesh" ? 1 : 0;
    EXPECT_EQ(meshes, 0u);
}
