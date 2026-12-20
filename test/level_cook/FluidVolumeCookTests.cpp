// A fluid volume cooks to its own entity: the sensor that says where the fluid
// is, and one mesh of the brush's level top that draws where it ends. That mesh
// is no part of the level's cells, so the pool under it bakes as if it were open.

#include "CookedSmapReaders.h"
#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "document/DocumentCook.h"
#include "document/EditorDocument.h"
#include "document/FluidSurfaceCook.h"

#include <assets/static_mesh/MeshLoader.h>
#include <assets/static_mesh/MeshValidation.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <physics/components/FluidVolume.h>
#include <render/EngineMaterialShaders.h>
#include <render/PointLightComponent.h>
#include <render/StaticMeshComponent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;

const Vec3d kHalf{ 2.0f, 1.0f, 3.0f };

class FluidVolumeCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_fluid_cook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        fs::create_directories(Root / "materials");
        fs::create_directories(Root / "levels");
        for (const char* name : { "gray", "water" })
            std::ofstream(Root / "materials" / (std::string(name) + ".smat")) << "{}";
        Doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/gray.smat" });
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    void HideInGame(EntityId entity)
    {
        BrushCookSettings settings;
        settings.VisibleInGame = false;
        Entities().AddComponent(entity, settings);
    }

    World& Entities() { return Doc.GetScene().GetRegistry().Components; }

    EntityId Pool(const Transform3f& transform, BrushMesh mesh = BrushOps::MakeBox(kHalf))
    {
        const EntityId entity = Doc.GetScene().CreateBrushFromMesh(transform, std::move(mesh));
        Entities().AddComponent(entity, BrushVolume{});
        Entities().AddComponent(entity, VolumeSensor{});
        Entities().AddComponent(entity, FluidVolume{});
        return entity;
    }

    DocumentCookResult Cook(bool rebuild = false)
    {
        const std::string level = (Root / "levels/pool.sscene").generic_string();
        EXPECT_TRUE(Doc.SaveAs(level));
        return CookDocument(level, Root, 16.0, &Logging, nullptr, {}, { .ForceRebuild = rebuild });
    }

    // The cooked entity that holds fluid.
    std::optional<SmapEntityRecord> CookedPool()
    {
        for (const SmapEntityRecord& record : ReadCookedScene(Root / ".cooked/levels/pool.smap").Entities)
            if (FindCookedComponent(record, "fluid_volume") != nullptr)
                return record;
        return std::nullopt;
    }

    // The one surface mesh the cook made.
    MeshGeometry Surface()
    {
        MeshGeometry geometry;
        EXPECT_TRUE(LoadMeshFromFile(Root / ".cooked/levels/pool/fluid_surface_0.smesh", geometry));
        return geometry;
    }

    bool DrawsASurface() { return fs::exists(Root / ".cooked/levels/pool/fluid_surface_0.smesh"); }

    std::string Lightmap()
    {
        std::ifstream file(Root / ".cooked/levels/pool/lightmap.stex", std::ios::binary);
        return { std::istreambuf_iterator<char>(file), {} };
    }

    fs::path Root;
    LoggingProvider Logging;
    EditorDocument Doc{ Logging };
};

BrushMesh WithTopPainted(BrushMesh mesh, const char* material)
{
    for (BrushFace& face : mesh.Faces)
        if (std::ranges::all_of(face.Loop, [&](std::uint32_t v) { return mesh.Vertices[v].Position.Y > 0.0f; }))
            face.Material.Material = AssetRef{ AssetType::Material, material };
    return mesh;
}

Transform3f Turned(const Vec3d& axis)
{
    Transform3f transform = Transform3f::Identity();
    transform.Rotation = Quatf::FromAxisAngle(axis, std::numbers::pi_v<float> / 6);
    return transform;
}
} // namespace

TEST_F(FluidVolumeCookTest, TheTopOfTheBrushIsDrawnByTheVolumesOwnEntity)
{
    Transform3f transform = Turned(Vec3d(0, 1, 0));
    transform.Position = Vec3d(5.0f, 2.0f, 0.0f);
    transform.Scale = Vec3d(2.0f, 1.0f, 1.0f);
    (void)Pool(transform, WithTopPainted(BrushOps::MakeBox(kHalf), "asset://materials/water.smat"));
    const DocumentCookResult result = Cook();
    ASSERT_TRUE(result.Success) << result.Error;

    const std::optional<SmapEntityRecord> pool = CookedPool();
    ASSERT_TRUE(pool.has_value());
    EXPECT_NE(FindCookedComponent(*pool, "collider"), nullptr);
    const JsonValue* drawn = FindCookedComponent(*pool, "StaticMesh");
    ASSERT_NE(drawn, nullptr);
    EXPECT_FALSE(drawn->Find("cast_shadows")->AsBool());
    ASSERT_EQ(drawn->Find("materials")->Size(), 1u) << "only the painted top is drawn";
    EXPECT_NE(JsonStringify(*drawn->Find("materials")).find("water.smat"), std::string::npos);

    // In the entity's own frame, so its scale and turn are not in the mesh twice.
    const MeshGeometry surface = Surface();
    const Aabb3d top = ComputeMeshBounds(surface.Vertices);
    EXPECT_NEAR(top.Max.X, kHalf.X, 1e-4f);
    EXPECT_NEAR(top.Min.X, -kHalf.X, 1e-4f);
    EXPECT_NEAR(top.Max.Z, kHalf.Z, 1e-4f);
    EXPECT_NEAR(top.Min.Z, -kHalf.Z, 1e-4f);
    EXPECT_NEAR(top.Min.Y, kHalf.Y, 1e-4f);
    EXPECT_NEAR(top.Max.Y, kHalf.Y, 1e-4f);
    EXPECT_TRUE(std::ranges::all_of(surface.Vertices, [](const StaticMeshVertex& v) { return v.Normal.Y > 0.999f; }));
}

// A wave above the brush is drawn when the brush itself is out of view.
TEST_F(FluidVolumeCookTest, TheSurfacesBoundsHoldItsWaves)
{
    Transform3f transform = Transform3f::Identity();
    transform.Scale = Vec3d(1.0f, 0.5f, 1.0f);
    (void)Pool(transform);
    ASSERT_TRUE(Cook().Success);
    const Aabb3d bounds = Surface().LocalBounds;
    EXPECT_NEAR(bounds.Max.Y, kHalf.Y + 2.0f * kFluidWaveReach, 1e-4f);
    EXPECT_NEAR(bounds.Min.Y, kHalf.Y - 2.0f * kFluidWaveReach, 1e-4f);
    EXPECT_NEAR(bounds.Max.X, kHalf.X, 1e-4f);
}

TEST_F(FluidVolumeCookTest, TheSurfaceIsCutAsFinelyAsItsVolumeAsks)
{
    const EntityId pool = Pool(Transform3f::Identity());
    const auto triangles = [this](const DocumentCookResult& cooked) {
        EXPECT_TRUE(cooked.Success) << cooked.Error;
        return Surface().Indices.size() / 3;
    };
    Entities().TryGet<FluidVolume>(pool)->SurfaceCell = 1.0f;
    DocumentCookResult result = Cook();
    EXPECT_GE(triangles(result), 2 * 24u) << "four metres by six, in squares of a metre";
    EXPECT_TRUE(result.Diagnostics.empty());

    Entities().TryGet<FluidVolume>(pool)->SurfaceCell = 0.0f;
    EXPECT_EQ(triangles(Cook()), 2u);

    Entities().TryGet<FluidVolume>(pool)->SurfaceCell = 0.01f;
    result = Cook();
    EXPECT_TRUE(result.Success) << result.Error;
    ASSERT_EQ(result.Diagnostics.size(), 1u);
    EXPECT_EQ(result.Diagnostics[0].Rule, "fluid.surface.cell");
}

// The engine's water is in no project's content.
TEST_F(FluidVolumeCookTest, ASurfaceMayWearAnEngineMaterial)
{
    (void)Pool(Transform3f::Identity(),
               WithTopPainted(BrushOps::MakeBox(kHalf), "asset://materials/engine/water.smat"));
    const DocumentCookResult result = Cook();
    ASSERT_TRUE(result.Success) << result.Error;
    const std::optional<SmapEntityRecord> pool = CookedPool();
    ASSERT_TRUE(pool.has_value());
    EXPECT_NE(JsonStringify(*FindCookedComponent(*pool, "StaticMesh")->Find("materials")).find("engine/water.smat"),
              std::string::npos);
}

TEST_F(FluidVolumeCookTest, ABoxLyingOnItsSideDrawsWhicheverFaceIsUp)
{
    Transform3f transform = Transform3f::Identity();
    transform.Rotation = Quatf::FromAxisAngle(Vec3d(0, 0, 1), std::numbers::pi_v<float> / 2);
    (void)Pool(transform);
    const DocumentCookResult result = Cook();
    ASSERT_TRUE(result.Success) << result.Error;
    for (const StaticMeshVertex& vertex : Surface().Vertices)
        EXPECT_NEAR(vertex.Position.X, kHalf.X, 1e-4f);
}

TEST_F(FluidVolumeCookTest, ATiltedVolumeRefusesTheCookByName)
{
    const EntityId pool = Pool(Turned(Vec3d(0, 0, 1)));
    const DocumentCookResult refused = Cook();
    EXPECT_FALSE(refused.Success);
    EXPECT_NE(refused.Error.find("not level"), std::string::npos) << refused.Error;

    // Undrawn, it has no face to disagree with the fluid it holds.
    HideInGame(pool);
    const DocumentCookResult undrawn = Cook();
    EXPECT_TRUE(undrawn.Success) << undrawn.Error;
}

TEST_F(FluidVolumeCookTest, AVolumeThatAlreadyDrawsAMeshHasNoPlaceForItsSurface)
{
    const EntityId pool = Pool(Transform3f::Identity());
    Entities().AddComponent(pool, StaticMeshComponent{});
    Doc.GetScene().RefreshDerivedTransforms();
    const FluidSurface surface =
        FluidSurfaceOf(Doc.GetScene(), pool, BrushEvaluationPolicy::Cook(), Doc.GetDefaultMaterial());
    EXPECT_TRUE(surface.Faces.empty());
    EXPECT_NE(surface.Refusal.find("already has a Static Mesh"), std::string::npos) << surface.Refusal;
}

TEST_F(FluidVolumeCookTest, AVolumeNotVisibleInGameHoldsFluidAndDrawsNothing)
{
    const EntityId pool = Pool(Transform3f::Identity());
    ASSERT_TRUE(Cook().Success);
    ASSERT_TRUE(DrawsASurface());

    HideInGame(pool);
    const DocumentCookResult result = Cook();
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_FALSE(result.CacheHit) << "the surface is part of what the cook is keyed by";
    const std::optional<SmapEntityRecord> cooked = CookedPool();
    ASSERT_TRUE(cooked.has_value());
    EXPECT_NE(FindCookedComponent(*cooked, "collider"), nullptr);
    EXPECT_EQ(FindCookedComponent(*cooked, "StaticMesh"), nullptr);
}

TEST_F(FluidVolumeCookTest, RepaintingTheSurfaceCooksItAgainAndNothingElseDoes)
{
    const EntityId pool = Pool(Transform3f::Identity());
    ASSERT_TRUE(Cook().Success);
    EXPECT_TRUE(Cook().CacheHit);

    Doc.GetScene().SetBrushMesh(pool, WithTopPainted(BrushOps::MakeBox(kHalf), "asset://materials/water.smat"));
    const DocumentCookResult repainted = Cook();
    ASSERT_TRUE(repainted.Success) << repainted.Error;
    EXPECT_FALSE(repainted.CacheHit);
}

TEST_F(FluidVolumeCookTest, AFluidBrushThatIsNoSensorRefusesTheCookByName)
{
    const EntityId pool = Pool(Transform3f::Identity());
    Entities().RemoveComponent<VolumeSensor>(pool);
    const DocumentCookResult result = Cook();
    EXPECT_FALSE(result.Success);
    EXPECT_NE(result.Error.find("volume_sensor"), std::string::npos) << result.Error;
}

TEST_F(FluidVolumeCookTest, APoolsFloorBakesAsBrightUnderTheSurfaceAsWithoutIt)
{
    (void)Doc.GetScene().CreateBrush(Vec3d{ 0, -1.5, 0 }, Vec3d{ 4, 0.25, 4 });
    const EntityId lamp = Doc.GetScene().CreateEntity(Vec3d{ 0, 4, 0 });
    PointLightComponent light{};
    light.Intensity = 40.0f;
    light.Range = 12.0f;
    light.BakeContribution = LightBakeContribution::Direct;
    Entities().AddComponent(lamp, light);
    ASSERT_TRUE(Cook().Success);
    const std::string open = Lightmap();
    ASSERT_FALSE(open.empty());

    (void)Pool(Transform3f::Identity());
    // Rebuilt: an unchanged light bake would be reused, and prove nothing.
    const DocumentCookResult result = Cook(/*rebuild*/ true);
    ASSERT_TRUE(result.Success) << result.Error;
    ASSERT_TRUE(DrawsASurface());
    EXPECT_TRUE(Lightmap() == open) << "the surface shaded or charted the bake";
}
