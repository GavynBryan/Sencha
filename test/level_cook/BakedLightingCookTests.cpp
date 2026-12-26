// End-to-end: a brush level with a LightBakeContribution::Direct light cooks
// to a per-zone lightmap atlas (.stex artifact + ZoneLightmap scene entity +
// vertex lightmap UVs), a None light leaves no atlas, and every bake input
// that changes the lightmap restales the cook hash. Headless: no AssetSystem,
// no graphics.

#include "cook/CookedLeftovers.h"
#include "cook/DocumentCook.h"
#include "CookedSmapReaders.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "brush/BrushMesh.h"
#include "brush/BrushOps.h"

#include <assets/static_mesh/MeshLoader.h>
#include <assets/texture/TextureLoader.h>
#include <core/assets/AssetRef.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <render/LightComponentTypes.h>
#include <render/PointLightComponent.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <assets/static_mesh/MeshGeometry.h>

#include "../support/ReadBytes.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace
{
namespace fs = std::filesystem;

CookProfile BakedWith(double CookBakeSettings::*setting, double value)
{
    CookProfile profile = BuiltInCookProfiles().front();
    profile.Bake.*setting = value;
    return profile;
}

CookProfile WithoutOcclusion()
{
    CookProfile profile = BuiltInCookProfiles().front();
    for (CookOutputPolicy& policy : profile.OutputPolicies)
        if (policy.Family == CookOutputFamilies::AmbientOcclusion)
            policy.Disposition = CookOutputDisposition::Withdraw;
    return profile;
}

class BakedLightingCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_bakelight_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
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

    // A floor slab at the origin plus a point light above it, authored with the
    // given bake contribution. Returns the saved level path.
    fs::path AuthorFloorWithLight(LightBakeContribution contribution,
                                  Vec3d lightPosition = Vec3d{ 0, 4, 0 },
                                  float intensity = 40.0f)
    {
        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(
            AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 }, Vec3d{ 4.0, 0.25, 4.0 });

        const EntityId lightEntity = doc.GetScene().CreateEntity(lightPosition);
        PointLightComponent light{};
        light.Color = Vec3d(1.0f, 1.0f, 1.0f);
        light.Intensity = intensity;
        light.Range = 12.0f;
        light.BakeContribution = contribution;
        doc.GetScene().GetRegistry().Components.AddComponent(lightEntity, light);

        const fs::path levelPath = Root / "levels/test.json";
        fs::create_directories(levelPath.parent_path());
        EXPECT_TRUE(doc.SaveAs(levelPath.generic_string()));
        return levelPath;
    }

    // Two coplanar quads sharing an edge, plus a Direct light. Toggling the
    // shared edge soft merges the two per-face charts into one without moving
    // a single vertex byte: the staleness case only the chart hash catches.
    fs::path AuthorCoplanarPair(bool sharedEdgeSoft)
    {
        BrushMesh mesh;
        mesh.Vertices = {
            BrushVertex{ Vec3d{ -2, 0, -1 } }, BrushVertex{ Vec3d{ 0, 0, -1 } },
            BrushVertex{ Vec3d{ 2, 0, -1 } },  BrushVertex{ Vec3d{ -2, 0, 1 } },
            BrushVertex{ Vec3d{ 0, 0, 1 } },   BrushVertex{ Vec3d{ 2, 0, 1 } },
        };
        mesh.Faces = {
            BrushFace{ { 0, 1, 4, 3 }, Vec3d{ 0, 1, 0 }, {} },
            BrushFace{ { 1, 2, 5, 4 }, Vec3d{ 0, 1, 0 }, {} },
        };
        if (sharedEdgeSoft)
            BrushSetEdgeSoft(mesh, 1, 4, true);

        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(
            AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        doc.GetScene().CreateBrushFromMesh(Transform3f{}, std::move(mesh));

        const EntityId lightEntity = doc.GetScene().CreateEntity(Vec3d{ 0, 3, 0 });
        PointLightComponent light{};
        light.Intensity = 20.0f;
        light.Range = 10.0f;
        light.BakeContribution = LightBakeContribution::Direct;
        doc.GetScene().GetRegistry().Components.AddComponent(lightEntity, light);

        const fs::path levelPath = Root / "levels/test.json";
        fs::create_directories(levelPath.parent_path());
        EXPECT_TRUE(doc.SaveAs(levelPath.generic_string()));
        return levelPath;
    }

    fs::path AuthorSplitReceiver(bool oppositeDiagonal, std::string_view stem)
    {
        const auto quad = [oppositeDiagonal](float minX, float maxX,
                                              float minZ, float maxZ)
        {
            BrushMesh mesh;
            mesh.Vertices = {
                BrushVertex{ Vec3d{ minX, 0, minZ } },
                BrushVertex{ Vec3d{ maxX, 0, minZ } },
                BrushVertex{ Vec3d{ maxX, 0, maxZ } },
                BrushVertex{ Vec3d{ minX, 0, maxZ } },
            };
            BrushFace face{ { 0, 3, 2, 1 }, {}, {} }; // +Y receiver
            if (oppositeDiagonal)
                std::rotate(face.Loop.begin(), face.Loop.begin() + 1, face.Loop.end());
            face.Normal = BrushComputeFaceNormal(mesh, face);
            mesh.Faces.push_back(std::move(face));
            return mesh;
        };

        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(
            AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        // Separate meshes deliberately duplicate the x=3 boundary vertices.
        // Positive coordinates keep this compact fixture in one cooked cell.
        doc.GetScene().CreateBrushFromMesh(
            Transform3f{}, quad(1.0f, 3.0f, -1.0f, 1.0f));
        doc.GetScene().CreateBrushFromMesh(
            Transform3f{}, quad(3.0f, 5.0f, -1.0f, 1.0f));

        // A small open, one-sided wall creates an actual shadow boundary on
        // the receiver and also proves occlusion is independent of its fan.
        BrushMesh blocker;
        blocker.Vertices = {
            BrushVertex{ Vec3d{ 3.75f, 0.05f, -0.2f } },
            BrushVertex{ Vec3d{ 3.75f, 2.0f, -0.2f } },
            BrushVertex{ Vec3d{ 3.75f, 2.0f, 0.2f } },
            BrushVertex{ Vec3d{ 3.75f, 0.05f, 0.2f } },
        };
        BrushFace blockerFace{ { 0, 1, 2, 3 }, {}, {} };
        if (oppositeDiagonal)
            std::rotate(blockerFace.Loop.begin(), blockerFace.Loop.begin() + 1,
                        blockerFace.Loop.end());
        blockerFace.Normal = BrushComputeFaceNormal(blocker, blockerFace);
        blocker.Faces.push_back(std::move(blockerFace));
        doc.GetScene().CreateBrushFromMesh(Transform3f{}, std::move(blocker));

        // High enough that the radiance gradient across the shared boundary
        // stays well within what the default 0.25 luxel grid can resolve; a
        // near-floor hotspot would put multiple radiance doublings inside one
        // luxel and make cross-parameterization comparisons meaningless.
        const EntityId lightEntity = doc.GetScene().CreateEntity(
            Vec3d{ 2.8f, 1.5f, 0.3f });
        PointLightComponent light{};
        light.Intensity = 8.0f;
        light.Range = 6.0f;
        light.BakeContribution = LightBakeContribution::Direct;
        doc.GetScene().GetRegistry().Components.AddComponent(lightEntity, light);

        const fs::path levelPath = Root / "levels" / (std::string(stem) + ".json");
        fs::create_directories(levelPath.parent_path());
        EXPECT_TRUE(doc.SaveAs(levelPath.generic_string()));
        return levelPath;
    }

    // Two coplanar floor quads duplicating the x=3 seam, a one-sided wall
    // standing exactly ON that seam, and a light on the left. The lighting on
    // the floor plane is discontinuous exactly along the seam: lit up to the
    // wall base, hard shadow behind it.
    fs::path AuthorSeamWall(std::string_view stem)
    {
        const auto quad = [](float minX, float maxX, float minZ, float maxZ)
        {
            BrushMesh mesh;
            mesh.Vertices = {
                BrushVertex{ Vec3d{ minX, 0, minZ } },
                BrushVertex{ Vec3d{ maxX, 0, minZ } },
                BrushVertex{ Vec3d{ maxX, 0, maxZ } },
                BrushVertex{ Vec3d{ minX, 0, maxZ } },
            };
            BrushFace face{ { 0, 3, 2, 1 }, {}, {} }; // +Y receiver
            face.Normal = BrushComputeFaceNormal(mesh, face);
            mesh.Faces.push_back(std::move(face));
            return mesh;
        };

        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(
            AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        doc.GetScene().CreateBrushFromMesh(
            Transform3f{}, quad(1.0f, 3.0f, -1.0f, 1.0f));
        doc.GetScene().CreateBrushFromMesh(
            Transform3f{}, quad(3.0f, 5.0f, -1.0f, 1.0f));

        BrushMesh wall;
        wall.Vertices = {
            BrushVertex{ Vec3d{ 3.0f, 0.0f, -1.0f } },
            BrushVertex{ Vec3d{ 3.0f, 2.0f, -1.0f } },
            BrushVertex{ Vec3d{ 3.0f, 2.0f, 1.0f } },
            BrushVertex{ Vec3d{ 3.0f, 0.0f, 1.0f } },
        };
        BrushFace wallFace{ { 0, 1, 2, 3 }, {}, {} };
        wallFace.Normal = BrushComputeFaceNormal(wall, wallFace);
        wall.Faces.push_back(std::move(wallFace));
        doc.GetScene().CreateBrushFromMesh(Transform3f{}, std::move(wall));

        const EntityId lightEntity = doc.GetScene().CreateEntity(
            Vec3d{ 1.5f, 1.0f, 0.0f });
        PointLightComponent light{};
        light.Intensity = 8.0f;
        light.Range = 8.0f;
        light.BakeContribution = LightBakeContribution::Direct;
        doc.GetScene().GetRegistry().Components.AddComponent(lightEntity, light);

        const fs::path levelPath = Root / "levels" / (std::string(stem) + ".json");
        fs::create_directories(levelPath.parent_path());
        EXPECT_TRUE(doc.SaveAs(levelPath.generic_string()));
        return levelPath;
    }

    Vec3d SampleLightmap(const TextureData& texture, Vec2d uv)
    {
        const float px = uv.X * texture.Width - 0.5f;
        const float py = uv.Y * texture.Height - 0.5f;
        const int x0 = static_cast<int>(std::floor(px));
        const int y0 = static_cast<int>(std::floor(py));
        const float tx = px - std::floor(px);
        const float ty = py - std::floor(py);
        const auto at = [&](int x, int y)
        {
            x = (x % static_cast<int>(texture.Width) + texture.Width) % texture.Width;
            y = (y % static_cast<int>(texture.Height) + texture.Height) % texture.Height;
            const std::size_t offset =
                (static_cast<std::size_t>(y) * texture.Width + x) * 4;
            std::uint32_t packed = 0;
            std::memcpy(&packed, texture.Blob.data() + offset, sizeof(packed));
            // RGB9E5 texel decode, the sampler's pre-filter conversion.
            const float scale = std::exp2(static_cast<float>(
                static_cast<int>(packed >> 27) - 15 - 9));
            return Vec3d{ static_cast<float>(packed & 0x1FFu) * scale,
                          static_cast<float>((packed >> 9) & 0x1FFu) * scale,
                          static_cast<float>((packed >> 18) & 0x1FFu) * scale };
        };
        const Vec3d top = at(x0, y0) * (1.0f - tx) + at(x0 + 1, y0) * tx;
        const Vec3d bottom = at(x0, y0 + 1) * (1.0f - tx)
            + at(x0 + 1, y0 + 1) * tx;
        return top * (1.0f - ty) + bottom * ty;
    }

    // Atlas radiance at the midpoint of the duplicated x=3, z=[-1,1] floor
    // seam, sampled through each side's independently packed
    // parameterization: [0] the x<3 chart, [1] the x>3 chart.
    std::array<Vec3d, 2> SeamMidpointRadiance(const fs::path& cookedRoot)
    {
        TextureData texture;
        std::string textureError;
        const std::vector<std::byte> textureBytes =
            ReadBytes(cookedRoot / "lightmap.stex");
        EXPECT_TRUE(LoadStexFromBytes(textureBytes, texture, &textureError))
            << textureError;

        MeshGeometry geometry;
        bool loadedMesh = false;
        for (const fs::directory_entry& entry : fs::directory_iterator(cookedRoot))
            if (entry.path().extension() == ".smesh")
            {
                EXPECT_FALSE(loadedMesh) << "fixture should cook into one cell";
                if (LoadMeshFromFile(entry.path(), geometry))
                    loadedMesh = true;
            }
        EXPECT_TRUE(loadedMesh);

        std::array<Vec3d, 2> radiance{};
        std::array<bool, 2> found{};
        for (std::size_t i = 0; i + 2 < geometry.Indices.size(); i += 3)
            for (int edge = 0; edge < 3; ++edge)
            {
                const StaticMeshVertex& a =
                    geometry.Vertices[geometry.Indices[i + edge]];
                const StaticMeshVertex& b =
                    geometry.Vertices[geometry.Indices[i + (edge + 1) % 3]];
                const StaticMeshVertex& opposite =
                    geometry.Vertices[geometry.Indices[i + (edge + 2) % 3]];
                // The opposite-vertex check keeps this to the floor charts: a
                // wall standing on the seam duplicates the same base edge.
                const bool shared = std::abs(a.Position.X - 3.0f) < 1e-6f
                    && std::abs(b.Position.X - 3.0f) < 1e-6f
                    && std::abs(a.Position.Y) < 1e-6f
                    && std::abs(b.Position.Y) < 1e-6f
                    && std::abs(opposite.Position.Y) < 1e-6f
                    && std::abs(std::abs(a.Position.Z - b.Position.Z) - 2.0f) < 1e-6f;
                if (!shared)
                    continue;
                const std::size_t side = opposite.Position.X < 3.0f ? 0 : 1;
                EXPECT_FALSE(found[side]);
                found[side] = true;
                radiance[side] = SampleLightmap(texture, Vec2d{
                    (a.LightmapU + b.LightmapU) * (0.5f / 65535.0f),
                    (a.LightmapV + b.LightmapV) * (0.5f / 65535.0f) });
            }
        EXPECT_TRUE(found[0]);
        EXPECT_TRUE(found[1]);
        return radiance;
    }

    bool AnyCellVertexHasLightmapUv()
    {
        for (const fs::directory_entry& entry :
             fs::recursive_directory_iterator(Root / ".cooked/levels/test"))
        {
            if (entry.path().extension() != ".smesh")
                continue;
            MeshGeometry geometry;
            EXPECT_TRUE(LoadMeshFromFile(entry.path(), geometry));
            for (const StaticMeshVertex& vertex : geometry.Vertices)
                if (vertex.LightmapU != 0 || vertex.LightmapV != 0)
                    return true;
        }
        return false;
    }

    // The cooked scene's ZoneLightmap payload, or nullopt when no entity
    // carries one (nothing baked, or lighting withdrawn).
    std::optional<JsonValue> CookedZoneLightmap()
    {
        return FindFirstCookedComponent(
            ReadCookedScene(Root / ".cooked/levels/test.smap"), "ZoneLightmap");
    }

    fs::path Root;
    LoggingProvider Logging;
};
} // namespace

TEST_F(BakedLightingCookTest, DirectLightBakesAtlasAndVertexUvs)
{
    const fs::path levelPath = AuthorFloorWithLight(LightBakeContribution::Direct);
    const DocumentCookResult result = CookDocument(levelPath, Root);
    ASSERT_TRUE(result.Success) << result.Error;
    ASSERT_FALSE(result.GeneratedMeshPaths.empty());

    EXPECT_EQ(result.DirectLightCount, 1u);
    EXPECT_GT(result.LightmapAtlasWidth, 0u);
    EXPECT_GT(result.LightmapAtlasHeight, 0u);
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    EXPECT_TRUE(CookedZoneLightmap().has_value());
    EXPECT_TRUE(AnyCellVertexHasLightmapUv());
}

TEST_F(BakedLightingCookTest, NonBakedLightLeavesNoAtlas)
{
    const fs::path levelPath = AuthorFloorWithLight(LightBakeContribution::None);
    const DocumentCookResult result = CookDocument(levelPath, Root);
    ASSERT_TRUE(result.Success) << result.Error;

    EXPECT_EQ(result.DirectLightCount, 0u);
    EXPECT_EQ(result.LightmapAtlasWidth, 0u);
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    EXPECT_FALSE(CookedZoneLightmap().has_value());
    EXPECT_FALSE(AnyCellVertexHasLightmapUv());
}

TEST_F(BakedLightingCookTest, AoPlaneBakesBesideTheAtlas)
{
    // The seam-wall fixture stands a wall on the floor: its base darkens the
    // nearby floor texels while open floor stays fully visible.
    const DocumentCookResult result =
        CookDocument(AuthorSeamWall("test"), Root);
    ASSERT_TRUE(result.Success) << result.Error;

    TextureData ao;
    std::string error;
    ASSERT_TRUE(LoadStexFromBytes(
        ReadBytes(Root / ".cooked/levels/test/ao.stex"), ao, &error)) << error;
    EXPECT_EQ(ao.Format, TexturePixelFormat::R8);
    EXPECT_EQ(ao.Width, result.LightmapAtlasWidth);
    EXPECT_EQ(ao.Height, result.LightmapAtlasHeight);
    ASSERT_EQ(ao.Blob.size(),
              static_cast<std::size_t>(ao.Width) * ao.Height);

    std::uint8_t darkest = 255;
    std::size_t fullyOpen = 0;
    for (const std::uint8_t texel : ao.Blob)
    {
        darkest = std::min(darkest, texel);
        if (texel == 255)
            ++fullyOpen;
    }
    EXPECT_LT(darkest, 200u);   // contact darkening near the wall base
    EXPECT_GT(fullyOpen, 0u);   // open floor and untouched fill stay white

    const std::optional<JsonValue> lightmap = CookedZoneLightmap();
    ASSERT_TRUE(lightmap.has_value());
    EXPECT_NE(lightmap->Find("ao"), nullptr);
}

TEST_F(BakedLightingCookTest, AoDisabledCooksNoPlane)
{
    const CookProfile noAo = WithoutOcclusion();
    const DocumentCookResult result = CookDocument(
        AuthorFloorWithLight(LightBakeContribution::Direct), Root,
        nullptr, nullptr, { .Profile = &noAo });
    ASSERT_TRUE(result.Success) << result.Error;

    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/test/ao.stex"));

    const std::optional<JsonValue> lightmap = CookedZoneLightmap();
    ASSERT_TRUE(lightmap.has_value());
    EXPECT_EQ(lightmap->Find("ao"), nullptr);
}

TEST_F(BakedLightingCookTest, NoLightingProfileWithdrawsPublishedLighting)
{
    const fs::path level = AuthorFloorWithLight(LightBakeContribution::Direct);
    const DocumentCookResult full = CookDocument(level, Root);
    ASSERT_TRUE(full.Success) << full.Error;
    ASSERT_TRUE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    ASSERT_TRUE(fs::exists(Root / ".cooked/levels/test/ao.stex"));

    const CookProfile& noLighting = BuiltInCookProfiles()[2];
    const DocumentCookResult unlit = CookDocument(
        level, Root, nullptr, nullptr,
        DocumentCookOptions{ .Profile = &noLighting });
    ASSERT_TRUE(unlit.Success) << unlit.Error;
    EXPECT_EQ(unlit.ProfileId, "no_lighting");
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/test/ao.stex"));

    EXPECT_FALSE(CookedZoneLightmap().has_value());
}

TEST_F(BakedLightingCookTest, OpeningTheProjectLeavesALivingLevelNothingToBakeAgain)
{
    const fs::path level = AuthorFloorWithLight(LightBakeContribution::Direct);
    ASSERT_TRUE(CookDocument(level, Root).Success);
    LoggingProvider logging;
    (void)ClearAndHoldCookedFolders({ &Root, 1 }, logging.GetLogger<BakedLightingCookTest>());

    EXPECT_TRUE(CookDocument(level, Root).CacheHit);
    const DocumentCookResult rebuilt =
        CookDocument(level, Root, nullptr, nullptr, DocumentCookOptions{ .Profile = &BuiltInCookProfiles()[2] });
    ASSERT_TRUE(rebuilt.Success) << rebuilt.Error;
    const DocumentCookResult relit = CookDocument(level, Root);
    EXPECT_NE(std::ranges::find(relit.ReusedSteps, CookStepIds::DirectLightmap), relit.ReusedSteps.end());
}

TEST_F(BakedLightingCookTest, LightingIsWithdrawnWithoutARecordOfTheLastCook)
{
    const fs::path level = AuthorFloorWithLight(LightBakeContribution::Direct);
    ASSERT_TRUE(CookDocument(level, Root).Success);
    ASSERT_TRUE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    fs::remove(Root / ".cooked/index.json");

    const DocumentCookResult unlit = CookDocument(level, Root, nullptr, nullptr,
                                                  DocumentCookOptions{ .Profile = &BuiltInCookProfiles()[2] });
    ASSERT_TRUE(unlit.Success) << unlit.Error;
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/test/ao.stex"));
}

// A structure-only recook that neither targets lighting nor withdraws it keeps
// the default Preserve disposition: the prior lightmap stays on disk AND the
// rebuilt cooked scene keeps referencing it through the ZoneLightmap component,
// so the preserved atlas is not orphaned into an effective withdrawal.
TEST_F(BakedLightingCookTest, PreserveLightingKeepsSceneReferencingTheAtlas)
{
    const fs::path level = AuthorFloorWithLight(LightBakeContribution::Direct);
    ASSERT_TRUE(CookDocument(level, Root).Success);
    ASSERT_TRUE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    const std::vector<std::byte> baseLightmap =
        ReadBytes(Root / ".cooked/levels/test/lightmap.stex");
    ASSERT_TRUE(CookedZoneLightmap().has_value());

    // Recook structure only. Lighting is neither targeted nor withdrawn, so its
    // disposition stays the default Preserve.
    CookProfile preserveLighting;
    preserveLighting.Id = "preserve_lighting_test";
    preserveLighting.Name = "Preserve Lighting Test";
    preserveLighting.TargetSteps = { std::string(CookStepIds::RenderMeshes) };

    const DocumentCookResult preserved = CookDocument(
        level, Root, nullptr, nullptr,
        DocumentCookOptions{ .Profile = &preserveLighting });
    ASSERT_TRUE(preserved.Success) << preserved.Error;

    // The atlas is preserved on disk, unchanged, and still referenced by the
    // rebuilt scene.
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));
    EXPECT_EQ(ReadBytes(Root / ".cooked/levels/test/lightmap.stex"), baseLightmap);
    EXPECT_TRUE(CookedZoneLightmap().has_value())
        << "a preserved lighting output must stay referenced by the cooked scene";
}

// A preserved output the plan promises but whose file has gone missing fails the
// cook before it stages anything, with a precise diagnostic and no mutation.
TEST_F(BakedLightingCookTest, MissingPreservedLightmapFailsBeforeCommit)
{
    const fs::path level = AuthorFloorWithLight(LightBakeContribution::Direct);
    ASSERT_TRUE(CookDocument(level, Root).Success);
    ASSERT_TRUE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));

    // The index still lists the atlas, but its file is gone.
    fs::remove(Root / ".cooked/levels/test/lightmap.stex");

    CookProfile preserveLighting;
    preserveLighting.Id = "preserve_lighting_test";
    preserveLighting.Name = "Preserve Lighting Test";
    preserveLighting.TargetSteps = { std::string(CookStepIds::RenderMeshes) };

    const DocumentCookResult preserved = CookDocument(
        level, Root, nullptr, nullptr,
        DocumentCookOptions{ .Profile = &preserveLighting });
    EXPECT_FALSE(preserved.Success);
    EXPECT_NE(preserved.Error.find("preserved cook artifact is missing"),
              std::string::npos) << preserved.Error;
}

// Preserve is cumulative: repeated structure-only recooks each keep the prior
// lightmap referenced and byte-identical, never orphaning it.
TEST_F(BakedLightingCookTest, PreserveLightingIsCumulativeAcrossStructureCooks)
{
    const fs::path level = AuthorFloorWithLight(LightBakeContribution::Direct);
    ASSERT_TRUE(CookDocument(level, Root).Success);
    const std::vector<std::byte> baseLightmap =
        ReadBytes(Root / ".cooked/levels/test/lightmap.stex");

    CookProfile structureOnly;
    structureOnly.Id = "structure_only_test";
    structureOnly.Name = "Structure Only Test";
    structureOnly.TargetSteps = { std::string(CookStepIds::RenderMeshes) };

    for (int pass = 0; pass < 2; ++pass)
    {
        const DocumentCookResult preserved = CookDocument(
            level, Root, nullptr, nullptr,
            DocumentCookOptions{ .Profile = &structureOnly });
        ASSERT_TRUE(preserved.Success) << preserved.Error;
        EXPECT_TRUE(CookedZoneLightmap().has_value());
        EXPECT_EQ(ReadBytes(Root / ".cooked/levels/test/lightmap.stex"), baseLightmap);
    }
}

TEST_F(BakedLightingCookTest, LightingProfileRestoresWithdrawnStepArtifacts)
{
    const fs::path level = AuthorFloorWithLight(LightBakeContribution::Direct);
    const DocumentCookResult full = CookDocument(level, Root);
    ASSERT_TRUE(full.Success) << full.Error;
    const std::vector<std::byte> originalLightmap =
        ReadBytes(Root / ".cooked/levels/test/lightmap.stex");
    const std::vector<std::byte> originalAo =
        ReadBytes(Root / ".cooked/levels/test/ao.stex");

    const CookProfile& noLighting = BuiltInCookProfiles()[2];
    const DocumentCookResult unlit = CookDocument(
        level, Root, nullptr, nullptr,
        DocumentCookOptions{ .Profile = &noLighting });
    ASSERT_TRUE(unlit.Success) << unlit.Error;
    ASSERT_FALSE(fs::exists(Root / ".cooked/levels/test/lightmap.stex"));

    const CookProfile& lightingOnly = BuiltInCookProfiles()[1];
    const DocumentCookResult restored = CookDocument(
        level, Root, nullptr, nullptr,
        DocumentCookOptions{ .Profile = &lightingOnly });
    ASSERT_TRUE(restored.Success) << restored.Error;
    EXPECT_FALSE(restored.CacheHit);
    EXPECT_NE(std::find(restored.ReusedSteps.begin(), restored.ReusedSteps.end(),
                        CookStepIds::DirectLightmap),
              restored.ReusedSteps.end());
    EXPECT_NE(std::find(restored.ReusedSteps.begin(), restored.ReusedSteps.end(),
                        CookStepIds::AmbientOcclusion),
              restored.ReusedSteps.end());
    EXPECT_EQ(ReadBytes(Root / ".cooked/levels/test/lightmap.stex"),
              originalLightmap);
    EXPECT_EQ(ReadBytes(Root / ".cooked/levels/test/ao.stex"), originalAo);
    EXPECT_TRUE(CookedZoneLightmap().has_value());
}

// Direct and AO cache independently: an AO-only parameter change reuses the
// direct atlas byte-for-byte and rebakes only AO. The seam-wall fixture has real
// occlusion, so a wider AO reach genuinely moves the AO plane.
TEST_F(BakedLightingCookTest, AoParameterChangeReusesDirectAtlas)
{
    const fs::path level = AuthorSeamWall("test");
    ASSERT_TRUE(CookDocument(level, Root).Success);
    const std::vector<std::byte> baseLightmap =
        ReadBytes(Root / ".cooked/levels/test/lightmap.stex");
    const std::vector<std::byte> baseAo =
        ReadBytes(Root / ".cooked/levels/test/ao.stex");

    const CookProfile widerAo = BakedWith(&CookBakeSettings::OcclusionReach, 2.0);
    const DocumentCookResult again =
        CookDocument(level, Root, nullptr, nullptr, { .Profile = &widerAo });
    ASSERT_TRUE(again.Success) << again.Error;
    EXPECT_FALSE(again.CacheHit);
    EXPECT_NE(std::find(again.ReusedSteps.begin(), again.ReusedSteps.end(),
                        CookStepIds::DirectLightmap),
              again.ReusedSteps.end())
        << "an AO-only change must reuse the direct atlas";
    EXPECT_EQ(std::find(again.ReusedSteps.begin(), again.ReusedSteps.end(),
                        CookStepIds::AmbientOcclusion),
              again.ReusedSteps.end())
        << "an AO-only change must rebake AO";
    EXPECT_EQ(ReadBytes(Root / ".cooked/levels/test/lightmap.stex"), baseLightmap);
    EXPECT_NE(ReadBytes(Root / ".cooked/levels/test/ao.stex"), baseAo);
}

// The mirror: a direct-light change (same geometry, brighter light) reuses the
// AO plane byte-for-byte and rebakes only the direct atlas.
TEST_F(BakedLightingCookTest, DirectLightChangeReusesAoPlane)
{
    const fs::path level =
        AuthorFloorWithLight(LightBakeContribution::Direct, Vec3d{ 0, 4, 0 }, 40.0f);
    ASSERT_TRUE(CookDocument(level, Root).Success);
    const std::vector<std::byte> baseLightmap =
        ReadBytes(Root / ".cooked/levels/test/lightmap.stex");
    const std::vector<std::byte> baseAo =
        ReadBytes(Root / ".cooked/levels/test/ao.stex");

    // Re-author the same floor and light position with a brighter light: the
    // surface samples and occlusion are unchanged, so AO reuses.
    AuthorFloorWithLight(LightBakeContribution::Direct, Vec3d{ 0, 4, 0 }, 80.0f);
    const DocumentCookResult again = CookDocument(level, Root);
    ASSERT_TRUE(again.Success) << again.Error;
    EXPECT_FALSE(again.CacheHit);
    EXPECT_NE(std::find(again.ReusedSteps.begin(), again.ReusedSteps.end(),
                        CookStepIds::AmbientOcclusion),
              again.ReusedSteps.end())
        << "a direct-light change must reuse the AO plane";
    EXPECT_EQ(std::find(again.ReusedSteps.begin(), again.ReusedSteps.end(),
                        CookStepIds::DirectLightmap),
              again.ReusedSteps.end())
        << "a direct-light change must rebake the direct atlas";
    EXPECT_EQ(ReadBytes(Root / ".cooked/levels/test/ao.stex"), baseAo);
    EXPECT_NE(ReadBytes(Root / ".cooked/levels/test/lightmap.stex"), baseLightmap);
}

TEST_F(BakedLightingCookTest, RestalesOnAoTuningOnlyWhenLightsExist)
{
    const CookProfile widerReach = BakedWith(&CookBakeSettings::OcclusionReach, 2.0);
    const CookProfile disabled = WithoutOcclusion();

    const fs::path lit = AuthorFloorWithLight(LightBakeContribution::Direct);
    const uint64_t litBase = CookDocument(lit, Root).ContentHash;
    const uint64_t litReach = CookDocument(lit, Root, nullptr, nullptr, { .Profile = &widerReach }).ContentHash;
    const uint64_t litOff = CookDocument(lit, Root, nullptr, nullptr, { .Profile = &disabled }).ContentHash;
    EXPECT_NE(litBase, litReach);
    EXPECT_NE(litBase, litOff);

    const fs::path unlit = AuthorFloorWithLight(LightBakeContribution::None);
    const uint64_t unlitBase = CookDocument(unlit, Root).ContentHash;
    const uint64_t unlitReach = CookDocument(unlit, Root, nullptr, nullptr, { .Profile = &widerReach }).ContentHash;
    const uint64_t unlitOff = CookDocument(unlit, Root, nullptr, nullptr, { .Profile = &disabled }).ContentHash;
    EXPECT_EQ(unlitBase, unlitReach);
    EXPECT_EQ(unlitBase, unlitOff);
}

TEST_F(BakedLightingCookTest, RestalesOnLightMove)
{
    const uint64_t before = CookDocument(
        AuthorFloorWithLight(LightBakeContribution::Direct, Vec3d{ 0, 4, 0 }),
        Root).ContentHash;
    const uint64_t after = CookDocument(
        AuthorFloorWithLight(LightBakeContribution::Direct, Vec3d{ 1, 4, 0 }),
        Root).ContentHash;
    EXPECT_NE(before, after);
}

TEST_F(BakedLightingCookTest, RestalesOnLightmapTuningOnlyWhenLightsExist)
{
    const CookProfile coarse = BakedWith(&CookBakeSettings::LightmapTexelSize, 0.5);
    const CookProfile wideCone = BakedWith(&CookBakeSettings::LightmapConeDegrees, 80.0);

    const fs::path lit = AuthorFloorWithLight(LightBakeContribution::Direct);
    const uint64_t litFine = CookDocument(lit, Root).ContentHash;
    const uint64_t litCoarse = CookDocument(lit, Root, nullptr, nullptr, { .Profile = &coarse }).ContentHash;
    const uint64_t litCone = CookDocument(lit, Root, nullptr, nullptr, { .Profile = &wideCone }).ContentHash;
    EXPECT_NE(litFine, litCoarse);
    EXPECT_NE(litFine, litCone);

    const fs::path unlit = AuthorFloorWithLight(LightBakeContribution::None);
    const uint64_t unlitFine = CookDocument(unlit, Root).ContentHash;
    const uint64_t unlitCoarse = CookDocument(unlit, Root, nullptr, nullptr, { .Profile = &coarse }).ContentHash;
    EXPECT_EQ(unlitFine, unlitCoarse);
}

TEST_F(BakedLightingCookTest, RestalesOnCoplanarSoftEdgeToggle)
{
    // The two-quad sheet is geometrically identical either way; only the
    // chart grouping changes, so this passes only if chart identity is part
    // of the cook hash.
    const uint64_t hard = CookDocument(AuthorCoplanarPair(false), Root).ContentHash;
    const uint64_t soft = CookDocument(AuthorCoplanarPair(true), Root).ContentHash;
    EXPECT_NE(hard, soft);
}

TEST_F(BakedLightingCookTest, SplitCoplanarMeshesBakeWithoutChartOrDiagonalSeams)
{
    const DocumentCookResult original = CookDocument(
        AuthorSplitReceiver(false, "split_original"), Root);
    const DocumentCookResult opposite = CookDocument(
        AuthorSplitReceiver(true, "split_opposite"), Root);
    ASSERT_TRUE(original.Success) << original.Error;
    ASSERT_TRUE(opposite.Success) << opposite.Error;

    const fs::path originalRoot = Root / ".cooked/levels/split_original";
    const fs::path oppositeRoot = Root / ".cooked/levels/split_opposite";
    // Full-pipeline metamorphism: chart construction/packing, two-sided
    // shadow BVH, raster, dilation, and texel encoding all agree across the
    // diagonal.
    EXPECT_EQ(ReadBytes(originalRoot / "lightmap.stex"),
              ReadBytes(oppositeRoot / "lightmap.stex"));

    // The lighting is continuous across the duplicated boundary, so the two
    // one-sided charts must agree there. Each side's boundary luxels average
    // supersamples pulled up to a quarter luxel into their own chart, so the
    // agreement bound is that offset times the local radiance gradient, far
    // below the step a chart mismatch would produce.
    const std::array<Vec3d, 2> seam = SeamMidpointRadiance(originalRoot);
    EXPECT_LT((seam[0] - seam[1]).Magnitude(), 0.15f)
        << "duplicated coplanar edge sampled different chart radiance";
}

TEST_F(BakedLightingCookTest, WallOnMeshSeamKeepsShadowSideDark)
{
    // The lit floor, the wall base, and the mesh seam all coincide at x=3:
    // the radiance on the floor plane steps hard exactly along the seam. The
    // left chart must stay lit up to the wall and the right chart fully
    // shadowed, with no averaging across the seam; blending the two sides
    // into the shared boundary texels renders as a bright fringe hugging the
    // wall on its shadow side.
    const DocumentCookResult result = CookDocument(
        AuthorSeamWall("seam_wall"), Root);
    ASSERT_TRUE(result.Success) << result.Error;

    const std::array<Vec3d, 2> seam =
        SeamMidpointRadiance(Root / ".cooked/levels/seam_wall");
    EXPECT_GT(seam[0].Magnitude(), 1.0f) << "lit side lost its one-sided limit";
    EXPECT_LT(seam[1].Magnitude(), 0.05f) << "light leaked across the seam";
}

// Cleanup runs before charts, so a level it changes bakes like any other: a
// wall with a doorway cut through it, a block sunk into the floor and another
// pressed flush against it, with cleanup on (the default) and with it off.
TEST_F(BakedLightingCookTest, ACutWallAndACleanedLevelBakeTheirLightmap)
{
    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    EditorScene& scene = doc.GetScene();
    scene.CreateBrush(Vec3d{ 0, 0, 0 }, Vec3d{ 4.0, 0.25, 4.0 });
    scene.CreateBrush(Vec3d{ 2, 0.5f, 0 }, Vec3d{ 0.5f, 0.5f, 0.5f });
    scene.CreateBrush(Vec3d{ 3, 0.5f, 0 }, Vec3d{ 0.5f, 0.5f, 0.5f });
    scene.CreateBrush(Vec3d{ 0, 1.5f, -2 }, Vec3d{ 2, 1.25f, 0.125f });
    BrushModifier subtract;
    subtract.Params = SubtractModifier{};
    scene.CreateBrushFromMesh(Transform3f::Translation(Vec3d{ 0, 1.0f, -2 }), BrushOps::MakeBox({ 0.5f, 0.75f, 0.5f }),
                              { subtract });
    const EntityId lightEntity = scene.CreateEntity(Vec3d{ 0, 3, 0 });
    PointLightComponent light{};
    light.Intensity = 30.0f;
    light.Range = 12.0f;
    light.BakeContribution = LightBakeContribution::Direct;
    scene.GetRegistry().Components.AddComponent(lightEntity, light);
    const fs::path level = Root / "levels/test.json";
    fs::create_directories(level.parent_path());
    ASSERT_TRUE(doc.SaveAs(level.generic_string()));

    const DocumentCookResult cleaned = CookDocument(level, Root);
    ASSERT_TRUE(cleaned.Success) << cleaned.Error;
    EXPECT_GT(cleaned.LightmapAtlasWidth, 0u);
    EXPECT_TRUE(AnyCellVertexHasLightmapUv());
    EXPECT_TRUE(std::ranges::none_of(cleaned.Diagnostics, [](const CookDiagnostic& d) {
        return d.Rule.starts_with("brush.cleanup");
    }));

    CookProfile asAuthored = BuiltInCookProfiles().front();
    asAuthored.Id = "as_authored";
    asAuthored.BuiltIn = false;
    asAuthored.BrushCleanup = { false, false, false };
    const DocumentCookResult authored = CookDocument(
        level, Root, nullptr, nullptr, DocumentCookOptions{ .Profile = &asAuthored });
    ASSERT_TRUE(authored.Success) << authored.Error;
    EXPECT_GT(authored.LightmapAtlasWidth, 0u);
}
