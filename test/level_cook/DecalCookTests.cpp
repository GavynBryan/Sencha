// Decals placed in a level reach the game as meshes cut out of what they lie on: a cell of brushes or a placed mesh.

#include "CookedSmapReaders.h"
#include "LevelWithMeshesFixture.h"

#include "document/CookGraph.h"
#include "document/DecalComponent.h"
#include "document/DocumentCook.h"
#include "document/EditorScene.h"
#include "document/EntityNameComponent.h"
#include "document/WorldCook.h"
#include "document/WorldDocument.h"

#include "../support/FarPlaces.h"
#include "../support/ReadBytes.h"

#include <assets/static_mesh/MeshLoader.h>
#include <core/assets/AssetPath.h>
#include <core/json/JsonParser.h>
#include <math/Quat.h>
#include <physics/components/RigidBody.h>
#include <render/EngineMaterialShaders.h>
#include <render/MaterialShaderCatalog.h>
#include <render/PointLightComponent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;
const Vec3d kOnWall{ 8, 8, 4 };

std::string PathOf(const JsonValue& reference)
{
    return reference.IsString() ? std::string(reference.AsString()) : std::string(reference.Find("path")->AsString());
}

// A decal's mesh as the cooked level draws it.
struct CookedDecal
{
    MeshGeometry Geometry;
    const JsonValue* Component = nullptr;
    const SmapEntityRecord* Entity = nullptr;

    // By section slot.
    [[nodiscard]] std::vector<std::string> Materials() const
    {
        std::vector<std::string> paths;
        for (const JsonValue& material : Component->Find("materials")->AsArray())
            paths.push_back(PathOf(material));
        return paths;
    }
    [[nodiscard]] int Order() const { return static_cast<int>(Component->Find("decal_order")->AsNumber()); }
    [[nodiscard]] bool IsOnAMesh() const { return Entity->Parent != UINT32_MAX; }
};

struct CookedLevel
{
    DocumentCookResult Result;
    SmapContents Scene;
    std::vector<CookedDecal> Decals;
    std::vector<MeshGeometry> Cells;
};

float AreaOf(const MeshGeometry& mesh, const Transform3f& toWorld = Transform3f::Identity())
{
    float area = 0.0f;
    const auto corner = [&](std::size_t i) { return toWorld.TransformPoint(mesh.Vertices[mesh.Indices[i]].Position); };
    for (std::size_t first = 0; first + 2 < mesh.Indices.size(); first += 3)
        area += (corner(first + 1) - corner(first)).Cross(corner(first + 2) - corner(first)).Magnitude() * 0.5f;
    return area;
}

class DecalCookTest : public LevelWithMeshesTest
{
protected:
    // `from` metres from kOnWall, facing +Z unless turned.
    static Transform3f Facing(const Vec3d& from, const Quatf& turn = Quatf::Identity())
    {
        return Transform3f{ kOnWall + from, turn, Vec3d::One() };
    }

    EntityId PlaceDecal(const Transform3f& at, Decal decal = {}, const AssetRef& material = kSticker, EntityId parent = {})
    {
        decal.Material = Material(material);
        EditorScene& scene = Document.GetScene();
        const EntityId entity = scene.CreateEntity(at, "Decal");
        scene.GetRegistry().Components.AddComponent(entity, decal);
        EXPECT_TRUE(!parent.IsValid() || scene.SetParent(entity, parent));
        scene.RefreshDerivedTransforms();
        return entity;
    }

    void Light(Vec3d at)
    {
        PointLightComponent light;
        light.Range = 20.0f;
        light.BakeContribution = LightBakeContribution::Direct;
        Document.GetScene().GetRegistry().Components.AddComponent(Document.GetScene().CreateEntity(at), light);
    }

    CookedLevel Cook(const DocumentCookOptions& options = {})
    {
        return ReadLevel(CookDocument(Document, "hall", Root, 16.0, Logging, &Assets, {}, options));
    }

    CookedLevel ReadLevel(DocumentCookResult result)
    {
        CookedLevel level;
        level.Result = std::move(result);
        EXPECT_TRUE(level.Result.Success) << level.Result.Error;
        if (!level.Result.Success)
            return level;
        level.Scene = ReadCookedScene(level.Result.CookedScenePath);
        for (const SmapEntityRecord& entity : level.Scene.Entities)
        {
            const JsonValue* component = FindCookedComponent(entity, "StaticMesh");
            const std::string mesh = component != nullptr ? PathOf(*component->Find("mesh")) : "";
            if (mesh.find("/cell_") != std::string::npos)
                level.Cells.push_back(CookedMesh(mesh));
            if (mesh.find("/decals_") != std::string::npos)
                level.Decals.push_back({ .Geometry = CookedMesh(mesh), .Component = component, .Entity = &entity });
        }
        return level;
    }

    MeshGeometry CookedMesh(const std::string& path)
    {
        MeshGeometry geometry;
        EXPECT_TRUE(LoadMeshFromFile(Root / ".cooked" / ContentRelativePath(path), geometry)) << path;
        return geometry;
    }

    // Every cooked file by its path, but for the records of the cook itself.
    std::map<std::string, std::vector<std::byte>> CookedFiles() const
    {
        std::map<std::string, std::vector<std::byte>> files;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(Root / ".cooked/levels"))
            if (entry.is_regular_file())
                files[entry.path().generic_string()] = ReadBytes(entry.path());
        return files;
    }

    static std::vector<std::string> DecalWarnings(const CookedLevel& level)
    {
        std::vector<std::string> messages;
        for (const CookDiagnostic& diagnostic : level.Result.Diagnostics)
            if (diagnostic.Rule.starts_with("decal."))
                messages.push_back(diagnostic.Message);
        return messages;
    }

    // A wall of 8 m a side whose face, with kOnWall in its middle, faces +Z.
    EntityId Wall() { return Box(kOnWall - Vec3d(0, 0, 1), 0, { 4, 4, 1 }); }

    // A wall that meets that one at a right angle in kOnWall and faces -X. The same cell holds both.
    EntityId SideWall() { return Box(kOnWall + Vec3d(1, 0, 2), 0, { 1, 4, 2 }); }

    static Transform3f IntoTheCorner() { return Facing({}, Quatf::FromAxisAngle(Vec3d::Up(), -kQuarterTurn / 2)); }

    // A second decal material, of the same kind.
    AssetRef Poster(int number)
    {
        const AssetRef poster{ AssetType::Material, std::format("asset://materials/poster_{}.smat", number) };
        WriteText(ContentRelativePath(poster.Path), R"({ "version": 2, "alpha_mode": "decal" })");
        return poster;
    }
};

// Whether every vertex of `decal` reads the lightmap where the surface under it does.
void ExpectLitAsItsSurface(const MeshGeometry& decal, const MeshGeometry& surface)
{
    for (const StaticMeshVertex& vertex : decal.Vertices)
    {
        float nearest = 1.0f;
        for (std::size_t first = 0; first < surface.Indices.size(); first += 3)
        {
            const StaticMeshVertex& a = surface.Vertices[surface.Indices[first]];
            const StaticMeshVertex& b = surface.Vertices[surface.Indices[first + 1]];
            const StaticMeshVertex& c = surface.Vertices[surface.Indices[first + 2]];
            const Vec3d normal = (b.Position - a.Position).Cross(c.Position - a.Position);
            const float whole = normal.Dot(normal);
            const Vec3d p = vertex.Position;
            const float alongB = (p - a.Position).Cross(c.Position - a.Position).Dot(normal) / whole;
            const float alongC = (b.Position - a.Position).Cross(p - a.Position).Dot(normal) / whole;
            const bool isInside = alongB > -1e-3f && alongC > -1e-3f && alongB + alongC < 1.001f;
            if (!isInside || std::abs((p - a.Position).Dot(normal)) > 1e-3f || a.Normal.Dot(vertex.Normal) < 0.99f)
                continue;
            const auto at = [&](std::uint16_t StaticMeshVertex::* axis) {
                return a.*axis + alongB * (b.*axis - a.*axis) + alongC * (c.*axis - a.*axis);
            };
            nearest = std::min(nearest, std::hypot(at(&StaticMeshVertex::LightmapU) - vertex.LightmapU,
                                                   at(&StaticMeshVertex::LightmapV) - vertex.LightmapV)
                                            / 65535.0f);
        }
        EXPECT_LT(nearest, 5e-5f) << vertex.Position;
    }
}
}

TEST_F(DecalCookTest, OneOnAWallIsCutOutOfItAndDrawnAsItsOwnEntity)
{
    Wall();
    PlaceDecal(Facing({ 1, 1, 0 }), Decal{ .Size = { 2, 1 }, .Order = 3 });
    const CookedLevel level = Cook();

    ASSERT_EQ(level.Decals.size(), 1u);
    const CookedDecal& decal = level.Decals[0];
    EXPECT_NEAR(AreaOf(decal.Geometry), 2.0f, 1e-3f);
    EXPECT_EQ(decal.Materials(), std::vector<std::string>{ kSticker.Path });
    EXPECT_EQ(decal.Order(), 3);
    EXPECT_FALSE(decal.Component->Find("cast_shadows")->AsBool());
    EXPECT_FALSE(decal.Component->Find("affects_baked_lighting")->AsBool());
    for (const StaticMeshVertex& vertex : decal.Geometry.Vertices)
        EXPECT_EQ(vertex.Normal, Vec3d(0, 0, 1));
    EXPECT_TRUE(DecalWarnings(level).empty());
    EXPECT_FALSE(FindFirstCookedComponent(level.Scene, "decal").has_value()) << "the game does not know the component";
}

TEST_F(DecalCookTest, OneFourKilometresOutIsCutAsPrecisely)
{
    const Vec3d out{ 4000, 0, 4000 };
    Box(kOnWall + out - Vec3d(0, 0, 1), 0, { 4, 4, 1 });
    PlaceDecal(Facing(out), Decal{ .Size = { 0.5f, 0.5f } });
    const CookedLevel level = Cook();
    ASSERT_EQ(level.Decals.size(), 1u);
    EXPECT_NEAR(AreaOf(level.Decals[0].Geometry), 0.25f, 1e-3f);
}

TEST_F(DecalCookTest, AnotherCookOfTheSameLevelWritesTheSameBytes)
{
    Wall();
    Light(kOnWall + Vec3d(0, 0, 3));
    PlaceDecal(Facing({ 0, 0, 0 }));
    PlaceDecal(Facing({ 0.5f, 0, 0 }), {}, Poster(1));
    Cook();
    const auto first = CookedFiles();
    EXPECT_FALSE(Cook({ .ForceRebuild = true }).Result.CacheHit);
    EXPECT_EQ(CookedFiles(), first);
}

TEST_F(DecalCookTest, EachZoneOfAWorldHoldsItsOwnDecal)
{
    const AssetRef poster = Poster(1);
    const MaterialHandle materials[] = { Material(kSticker), Material(poster) };
    Material(kPlain);
    WorldDocument world(Logging);
    world.SetContentRoots({ Root });
    world.SetAssetEnvironment(Assets);
    world.NewWorld("two");
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(world.SetZoneBounds(second, Aabb3d::FromMinMax(Vec3d(24, 0, -5), Vec3d(40, 4, 5))));
    // A wall 2 m a side with one decal in the middle of its face, `along` metres down X.
    const auto furnish = [&](float along, MaterialHandle material) {
        EditorDocument& zone = world.FocusDocument();
        zone.SetDefaultMaterial(kPlain);
        EditorScene& scene = zone.GetScene();
        scene.CreateBrushFromMesh(Transform3f::Translation({ along, 0, -1 }), BrushOps::MakeBox({ 1, 1, 1 }));
        const EntityId decal = scene.CreateEntity(Transform3f::Translation({ along, 0, 0 }), "Decal");
        scene.GetRegistry().Components.AddComponent(decal, Decal{ .Material = material });
        scene.RefreshDerivedTransforms();
    };
    furnish(0.0f, materials[0]);
    ASSERT_TRUE(world.SetFocusZone(second));
    furnish(32.0f, materials[1]);
    ASSERT_TRUE(world.SaveWorldAs((Root / "two.sworld").string()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, &Assets);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const std::vector<std::byte> bytes = ReadBytes(cooked.CookedManifestPath);
    const auto json = JsonParse({ reinterpret_cast<const char*>(bytes.data()), bytes.size() });
    ASSERT_TRUE(json.has_value());
    std::string error;
    const auto manifest = ReadWorldPartitionManifest(*json, &error);
    ASSERT_TRUE(manifest.has_value());
    ASSERT_EQ(manifest->Zones.size(), 2u);

    const std::string own[] = { kSticker.Path, poster.Path };
    for (std::size_t zone = 0; zone < 2; ++zone)
    {
        DocumentCookResult zoneCook;
        zoneCook.Success = true;
        zoneCook.CookedScenePath = Root / manifest->Zones[zone].CookedSceneRef;
        const CookedLevel level = ReadLevel(std::move(zoneCook));
        ASSERT_EQ(level.Decals.size(), 1u) << "zone " << zone;
        EXPECT_EQ(level.Decals[0].Materials(), std::vector<std::string>{ own[zone] });
    }
}

TEST_F(DecalCookTest, ThoseOfOneOrderShareAMeshInDocumentOrder)
{
    Wall();
    const AssetRef poster = Poster(1);
    PlaceDecal(Facing({ 0, 0, 0 }), {}, kSticker);
    PlaceDecal(Facing({ 0, 0, 0 }), Decal{ .Order = 1 }, poster);
    PlaceDecal(Facing({ 0.1f, 0, 0 }), {}, poster);
    PlaceDecal(Facing({ 0.2f, 0, 0 }), {}, kSticker);
    PlaceDecal(Facing({ 0.3f, 0, 0 }), {}, kSticker);
    const CookedLevel level = Cook();

    ASSERT_EQ(level.Decals.size(), 2u);
    EXPECT_EQ(level.Decals[0].Order(), 0);
    EXPECT_EQ(level.Decals[0].Materials(), (std::vector<std::string>{ kSticker.Path, poster.Path, kSticker.Path }));
    EXPECT_EQ(level.Decals[1].Order(), 1);
}

TEST_F(DecalCookTest, OneAcrossACornerLiesOnBothWalls)
{
    Wall();
    SideWall();
    PlaceDecal(IntoTheCorner(), Decal{ .Depth = 2.0f });
    const CookedLevel level = Cook();

    ASSERT_EQ(level.Decals.size(), 1u);
    float onWall = 0.0f;
    float onSide = 0.0f;
    for (const StaticMeshVertex& vertex : level.Decals[0].Geometry.Vertices)
        (vertex.Normal.Z > 0.5f ? onWall : onSide) += 1.0f;
    EXPECT_GT(onWall, 0.0f);
    EXPECT_GT(onSide, 0.0f);
    EXPECT_NEAR(AreaOf(level.Decals[0].Geometry), std::numbers::sqrt2_v<float>, 1e-3f);
}

TEST_F(DecalCookTest, OneOverALightmapSeamReadsEachSidesOwnPart)
{
    Wall();
    SideWall();
    Light(kOnWall + Vec3d(-3, 0, 3));
    PlaceDecal(IntoTheCorner(), Decal{ .Depth = 2.0f });
    const CookedLevel level = Cook();

    ASSERT_EQ(level.Decals.size(), 1u);
    EXPECT_TRUE(GeometryHasLightmapUvs(level.Decals[0].Geometry));
    ASSERT_EQ(level.Cells.size(), 1u);
    ExpectLitAsItsSurface(level.Decals[0].Geometry, level.Cells[0]);
}

TEST_F(DecalCookTest, ACookThatKeepsTheLightOfAnEarlierOneLightsANewDecalAsItsSurface)
{
    Wall();
    SideWall();
    Light(kOnWall + Vec3d(-3, 0, 3));
    Cook();
    const std::filesystem::path lightmap = Root / ".cooked/levels/hall/lightmap.stex";
    const std::vector<std::byte> light = ReadBytes(lightmap);
    PlaceDecal(IntoTheCorner(), Decal{ .Depth = 2.0f });
    const CookedLevel level = Cook();

    EXPECT_FALSE(level.Result.CacheHit);
    EXPECT_NE(std::ranges::find(level.Result.ReusedSteps, CookStepIds::DirectLightmap), level.Result.ReusedSteps.end());
    EXPECT_EQ(ReadBytes(lightmap), light);
    ASSERT_EQ(level.Decals.size(), 1u);
    ASSERT_EQ(level.Cells.size(), 1u);
    EXPECT_TRUE(GeometryHasLightmapUvs(level.Decals[0].Geometry));
    ExpectLitAsItsSurface(level.Decals[0].Geometry, level.Cells[0]);
}

// A placed panel of 1 m legs, its right angle at the entity and its face toward +Z.
class DecalOnAMeshTest : public DecalCookTest
{
protected:
    void SetUp() override
    {
        DecalCookTest::SetUp();
        WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(1));
        WriteMesh("meshes/panel_of_two.smesh", TriangleDrawnBySections(2));
    }

    EntityId Panel(const Transform3f& at) { return PlaceMesh(at, "asset://meshes/panel.smesh", { kPlain }); }

    void MakeItMove(EntityId entity)
    {
        Document.GetScene().GetRegistry().Components.AddComponent(entity, RigidBody{ .Motion = BodyMotion::Dynamic });
    }
};

TEST_F(DecalOnAMeshTest, OneOnAPlacedMeshIsItsChildAndReadsItsPartOfTheLightmap)
{
    Light(kOnWall + Vec3d(0, 0, 3));
    Panel(Facing({}));
    PlaceDecal(Facing({}), Decal{ .Size = { 0.5f, 0.5f } });
    const CookedLevel level = Cook();

    ASSERT_EQ(level.Decals.size(), 1u);
    const CookedDecal& decal = level.Decals[0];
    EXPECT_NEAR(AreaOf(decal.Geometry), 0.0625f, 1e-4f) << "a quarter of it is over the panel";
    ASSERT_TRUE(decal.IsOnAMesh());
    const JsonValue* panel = FindCookedComponent(level.Scene.Entities[decal.Entity->Parent], "StaticMesh");
    ASSERT_NE(panel, nullptr);
    const JsonValue::Array& scaleBias = panel->Find("lightmap_scale_bias")->AsArray();
    EXPECT_NE(scaleBias[2].AsNumber(), 0.0) << "the panel has no part of the lightmap";
    for (std::size_t i = 0; i < 4; ++i)
        EXPECT_EQ(decal.Component->Find("lightmap_scale_bias")->AsArray()[i].AsNumber(), scaleBias[i].AsNumber());
}

TEST_F(DecalOnAMeshTest, AddingAndRemovingAComponentDoesNotChangeWhatALevelCooksTo)
{
    Light(kOnWall + Vec3d(0, 0, 3));
    const EntityId first = Panel(Facing({}));
    Panel(Transform3f{ kOnWall + Vec3d(2, 0, 0), Quatf::Identity(), Vec3d(2, 2, 2) });
    PlaceDecal(Facing({}));
    PlaceDecal(Facing({ 2, 0, 0 }));
    Cook();
    const auto before = CookedFiles();

    World& world = Document.GetScene().GetRegistry().Components;
    world.AddComponent(first, RigidBody{ .Motion = BodyMotion::Dynamic });
    world.RemoveComponent<RigidBody>(first);
    Document.GetScene().RefreshDerivedTransforms();
    EXPECT_FALSE(Cook({ .ForceRebuild = true }).Result.CacheHit);
    EXPECT_EQ(CookedFiles(), before);
}

TEST_F(DecalOnAMeshTest, OneInAPlacedPrefabLiesOnThePrefabsMesh)
{
    Document.SetContentRoots({ Root });
    Document.SetAssetEnvironment(Assets);
    const EntityId panel = Panel(Transform3f::Identity());
    PlaceDecal(Transform3f::Translation({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } }, kSticker, panel);
    std::filesystem::create_directories(Root / "prefabs");
    ASSERT_TRUE(Document.SaveAs((Root / "prefabs/sign.sscene").generic_string()));

    EditorDocument street{ Logging };
    street.SetContentRoots({ Root });
    street.SetAssetEnvironment(Assets);
    ASSERT_TRUE(street.PlaceSceneInstance("asset://prefabs/sign.sscene", Facing({}), {}, nullptr).IsValid());
    const CookedLevel level = ReadLevel(CookDocument(street, "street", Root, 16.0, Logging, &Assets));

    ASSERT_EQ(level.Decals.size(), 1u);
    EXPECT_TRUE(level.Decals[0].IsOnAMesh());
    EXPECT_NEAR(AreaOf(level.Decals[0].Geometry), 0.04f, 1e-4f);
}

TEST_F(DecalOnAMeshTest, OneParentedToAMovingMeshLiesOnThatOnly)
{
    Wall();
    const EntityId crate = Panel(Facing({ 0, 0, 0.05f }));
    MakeItMove(crate);
    PlaceDecal(Transform3f::Translation({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } }, kSticker, crate);
    const CookedLevel level = Cook();

    ASSERT_EQ(level.Decals.size(), 1u) << "the wall behind it takes none";
    EXPECT_TRUE(level.Decals[0].IsOnAMesh());
    EXPECT_NEAR(AreaOf(level.Decals[0].Geometry), 0.04f, 1e-4f);
}

TEST_F(DecalOnAMeshTest, OneOnTheLevelLeavesOutWhatMoves)
{
    Wall();
    MakeItMove(Panel(Facing({ 0, 0, 0.05f })));
    Panel(Facing({ 0, 0, 0.1f }));
    PlaceDecal(Facing({}), Decal{ .Size = { 0.5f, 0.5f }, .Depth = 0.5f });
    const CookedLevel level = Cook();

    ASSERT_EQ(level.Decals.size(), 2u) << "the wall and the panel that stands still";
    EXPECT_FALSE(level.Decals[0].IsOnAMesh());
    EXPECT_TRUE(level.Decals[1].IsOnAMesh());
}

TEST_F(DecalOnAMeshTest, OneTakesTheSamePictureHoweverTheMeshIsPlaced)
{
    struct Case
    {
        const char* Name;
        Vec3d Scale;
        float Metres;
    };
    for (const Case& c : { Case{ "plain", { 1, 1, 1 }, 0 }, Case{ "mirrored", { -1, 1, 1 }, 0 },
                           Case{ "uneven", { 3, 0.5f, 2 }, 0 }, Case{ "far", { 1, 1, 1 }, 4000 },
                           Case{ "far, mirrored and uneven", { -3, 0.5f, 2 }, 4000 } })
    {
        SCOPED_TRACE(c.Name);
        const Quatf turn = far_places::TurnedDegrees(30, 20, 10);
        const Transform3f panel{ far_places::PlaceOut(c.Metres, 0), turn, c.Scale };
        const EntityId mesh = Panel(panel);
        // A picture of 10 cm in the middle of the panel.
        const EntityId decal = PlaceDecal(Transform3f{ panel.TransformPoint({ 0.3f, 0.3f, 0 }), turn, Vec3d::One() },
                                          Decal{ .Size = { 0.1f, 0.1f }, .Depth = 0.1f });
        const CookedLevel level = Cook();
        if (level.Decals.size() == 1)
        {
            EXPECT_NEAR(AreaOf(level.Decals[0].Geometry, panel), 0.01f, 2e-4f);
            for (const StaticMeshVertex& vertex : level.Decals[0].Geometry.Vertices)
                EXPECT_EQ(vertex.Tangent.W, c.Scale.X < 0 ? 1.0f : -1.0f);
        }
        EXPECT_EQ(level.Decals.size(), 1u);
        Document.GetScene().DestroyEntity(decal);
        Document.GetScene().DestroyEntity(mesh);
    }
}

TEST_F(DecalOnAMeshTest, AMeshScaledToNothingTakesNoneAndCooks)
{
    Panel(Transform3f{ kOnWall, Quatf::Identity(), { 0, 1, 1 } });
    PlaceDecal(Facing({}));
    const CookedLevel level = Cook();
    EXPECT_TRUE(level.Decals.empty());
    EXPECT_EQ(DecalWarnings(level).size(), 1u);
}

TEST_F(DecalOnAMeshTest, OnlyDrawnOpaqueSectionsWhoseShaderMovesNothingTakeThem)
{
    MaterialShaderCatalog shaders;
    RegisterEngineMaterialShaders(shaders);
    Assets.Materials.UseShaders(shaders);
    WriteText("materials/grate.smat", R"({ "version": 2, "alpha_mode": "mask" })");
    WriteText("materials/glass.smat", R"({ "version": 2, "alpha_mode": "blend" })");
    WriteText("materials/waves.smat", R"({ "version": 2, "shader": "sencha.fluid_surface" })");
    WriteText("materials/unknown_shader.smat", R"({ "version": 2, "shader": "game.not_registered" })");

    PlaceDecal(Facing({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } });
    const auto takesOne = [&](const AssetRef& first, std::uint32_t sectionMask = ~0u, bool visible = true) {
        const EntityId panel = PlaceMesh(Facing({}), "asset://meshes/panel_of_two.smesh", { first, kSticker });
        StaticMeshComponent& mesh = *Document.GetScene().GetRegistry().Components.TryGet<StaticMeshComponent>(panel);
        mesh.SectionMask = sectionMask;
        mesh.Visible = visible;
        const std::vector<CookedDecal> decals = Cook().Decals;
        Document.GetScene().DestroyEntity(panel);
        return decals.size() == 1 && std::abs(AreaOf(decals[0].Geometry) - 0.04f) < 1e-4f;
    };
    const auto named = [](const char* name) {
        return AssetRef{ AssetType::Material, std::format("asset://materials/{}.smat", name) };
    };
    EXPECT_TRUE(takesOne(kPlain));
    EXPECT_TRUE(takesOne(named("unknown_shader"))) << "it is drawn as a plain surface";
    EXPECT_FALSE(takesOne(named("grate")));
    EXPECT_FALSE(takesOne(named("glass")));
    EXPECT_FALSE(takesOne(named("waves")));
    EXPECT_FALSE(takesOne(kSticker));
    EXPECT_FALSE(takesOne(kPlain, 0b10));
    EXPECT_FALSE(takesOne(kPlain, ~0u, false));
}

TEST_F(DecalCookTest, ABrushFaceOfAGrateTakesNone)
{
    WriteText("materials/plain.smat", R"({ "version": 2, "alpha_mode": "mask" })");
    Wall();
    PlaceDecal(Facing({}));
    EXPECT_TRUE(Cook().Decals.empty());
}

TEST_F(DecalCookTest, OneThatLiesOnNothingIsNamedByEveryCook)
{
    Wall();
    const EntityId stray = PlaceDecal(Facing({ 0, 0, 2 }));
    PlaceDecal(Facing({}));
    std::vector<std::string> warnings = DecalWarnings(Cook());
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_TRUE(warnings[0].starts_with("Decal lies on nothing")) << warnings[0];

    Document.GetScene().GetRegistry().Components.TryGet<EntityNameComponent>(stray)->Value = InlineString<64>("Poster");
    const CookedLevel again = Cook();
    EXPECT_TRUE(again.Result.CacheHit);
    warnings = DecalWarnings(again);
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_TRUE(warnings[0].starts_with("Poster lies on nothing")) << warnings[0];
}

TEST_F(DecalOnAMeshTest, OneThatCannotBeLaidIsLeftOutAndSaysWhy)
{
    Wall();
    const EntityId group = Document.GetScene().CreateEntity(kOnWall);
    MakeItMove(group);
    PlaceDecal(Facing({}), {}, kPlain);
    PlaceDecal(Facing({}), Decal{ .Depth = 0.0f });
    PlaceDecal(Transform3f{ kOnWall, Quatf::Identity(), { 0, 1, 1 } });
    PlaceDecal(Transform3f::Identity(), {}, kSticker, group);
    Document.GetScene().GetRegistry().Components.TryGet<Decal>(PlaceDecal(Facing({})))->Material = {};
    const CookedLevel level = Cook();

    EXPECT_TRUE(level.Decals.empty());
    const std::vector<std::string> warnings = DecalWarnings(level);
    ASSERT_EQ(warnings.size(), 5u);
    const char* const reasons[] = { "alpha mode is not decal", "no width, no height or no depth",
                                    "no width, no height or no depth", "moves and draws no mesh", "names no material" };
    for (std::size_t i = 0; i < 5; ++i)
        EXPECT_NE(warnings[i].find(reasons[i]), std::string::npos) << warnings[i];
}

TEST_F(DecalCookTest, AHiddenOneIsNotInTheLevel)
{
    Wall();
    const EntityId hidden = PlaceDecal(Facing({}));
    Document.GetScene().SetEntityVisible(hidden, false);
    const CookedLevel level = Cook();
    EXPECT_TRUE(level.Decals.empty());
    EXPECT_TRUE(DecalWarnings(level).empty());
}

TEST_F(DecalCookTest, RunsOfMaterialsPastAMeshsSectionsGoToASecondMeshWithAWarning)
{
    Wall();
    const AssetRef poster = Poster(1);
    for (std::size_t i = 0; i < kMaxMeshSections; ++i)
        PlaceDecal(Facing({}), {}, i % 2 == 0 ? kSticker : poster);
    const CookedLevel full = Cook();
    ASSERT_EQ(full.Decals.size(), 1u);
    EXPECT_EQ(full.Decals[0].Geometry.Sections.size(), kMaxMeshSections);
    EXPECT_TRUE(DecalWarnings(full).empty());

    PlaceDecal(Facing({}));
    const CookedLevel over = Cook();
    ASSERT_EQ(over.Decals.size(), 2u);
    EXPECT_EQ(over.Decals[0].Geometry.Sections.size(), kMaxMeshSections);
    EXPECT_EQ(over.Decals[1].Geometry.Sections.size(), 1u);
    ASSERT_EQ(DecalWarnings(over).size(), 1u);
    EXPECT_NE(DecalWarnings(over)[0].find("order 0"), std::string::npos) << DecalWarnings(over)[0];
    EXPECT_EQ(DecalWarnings(Cook()), DecalWarnings(over)) << "a cook with nothing to do says it too";
}

TEST_F(DecalOnAMeshTest, AChangeToOneOrToWhatItLiesOnCooksAgain)
{
    Wall();
    const EntityId panel = Panel(Facing({ 0, 0, 0.05f }));
    const EntityId decal = PlaceDecal(Facing({}));
    World& world = Document.GetScene().GetRegistry().Components;
    Cook();
    ASSERT_TRUE(Cook().Result.CacheHit);

    const std::pair<const char*, std::function<void()>> changes[] = {
        { "its place", [&] { Document.GetScene().SetTransform(decal, Facing({ 0.1f, 0, 0 })); } },
        { "its size", [&] { world.TryGet<Decal>(decal)->Size.X = 2.0f; } },
        { "its depth", [&] { world.TryGet<Decal>(decal)->Depth = 0.5f; } },
        { "its order", [&] { world.TryGet<Decal>(decal)->Order = -1; } },
        { "its angle", [&] { world.TryGet<Decal>(decal)->LargestFacingAngle = 0.5f; } },
        { "its material", [&] { world.TryGet<Decal>(decal)->Material = Material(Poster(1)); } },
        { "the wall's material", [&] { WriteText("materials/plain.smat", R"({ "version": 2, "alpha_mode": "mask" })"); } },
        { "the mesh's file", [&] { WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(2)); } },
        { "whether the mesh moves", [&] { MakeItMove(panel); } },
        { "whether its material is a decal's", [&] { WriteText("materials/poster_1.smat", R"({ "version": 2 })"); } },
    };
    for (const auto& [name, change] : changes)
    {
        change();
        Document.GetScene().RefreshDerivedTransforms();
        EXPECT_FALSE(Cook().Result.CacheHit) << name;
        EXPECT_TRUE(Cook().Result.CacheHit) << name;
    }
}
