// What the cook makes of a decal material: it blocks no baked light and hides no surface, and a brush
// painted with one is named, since nothing lies behind it.

#include "brush/BrushOps.h"
#include "document/BakeTriangleGather.h"
#include "document/DocumentBakeOcclusion.h"
#include "document/DocumentCook.h"
#include "document/DocumentCookFingerprints.h"
#include "document/DocumentCookRequest.h"
#include "document/DocumentCookSnapshot.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EntityLabel.h"

#include <assets/runtime/RuntimeAssets.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <assets/static_mesh/MeshSerializer.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <render/StaticMeshComponent.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
namespace fs = std::filesystem;

const AssetRef kPlain{ AssetType::Material, "asset://materials/plain.smat" };
const AssetRef kSticker{ AssetType::Material, "asset://materials/sticker.smat" };

class DecalMaterialCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path() / ("sencha_decal_cook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        fs::create_directories(Root / "materials");
        std::ofstream(Root / "materials/plain.smat") << R"({ "version": 2 })";
        std::ofstream(Root / "materials/sticker.smat") << R"({ "version": 2, "alpha_mode": "decal" })";
        Document.SetDefaultMaterial(kPlain);
    }

    void TearDown() override
    {
        std::error_code ignored;
        fs::remove_all(Root, ignored);
    }

    // A box whose first `stickerFaces` faces wear the decal material and whose others name none.
    EntityId Box(Vec3d center, std::size_t stickerFaces)
    {
        BrushMesh mesh = BrushOps::MakeBox({ 1, 1, 1 });
        for (std::size_t face = 0; face < stickerFaces; ++face)
            mesh.Faces[face].Material.Material = kSticker;
        const EntityId box = Document.GetScene().CreateBrushFromMesh(Transform3f::Translation(center), std::move(mesh));
        Document.GetScene().RefreshDerivedTransforms();
        return box;
    }

    // One lightmapped triangle, drawn by a section of slot 0 and again by one of slot 1.
    void WriteMeshOfTwoCoincidentSections(std::string_view name)
    {
        MeshGeometry mesh;
        for (const auto& [x, y] : { std::pair{ 0.0f, 0.0f }, std::pair{ 1.0f, 0.0f }, std::pair{ 0.0f, 1.0f } })
        {
            StaticMeshVertex vertex;
            vertex.Position = Vec3d(x, y, 0.0f);
            vertex.Normal = Vec3d(0.0f, 0.0f, 1.0f);
            vertex.Tangent = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
            vertex.LightmapU = static_cast<std::uint16_t>(x * 65535.0f);
            vertex.LightmapV = static_cast<std::uint16_t>(y * 65535.0f);
            mesh.Vertices.push_back(vertex);
        }
        mesh.Indices = { 0, 1, 2, 0, 1, 2 };
        mesh.LocalBounds = Aabb3d::FromMinMax(Vec3d(0, 0, 0), Vec3d(1, 1, 0));
        mesh.Sections = { StaticMeshSection{ .IndexOffset = 0, .IndexCount = 3, .VertexCount = 3, .MaterialSlot = 0 },
                          StaticMeshSection{ .IndexOffset = 3, .IndexCount = 3, .VertexCount = 3, .MaterialSlot = 1 } };
        fs::create_directories(Root / "meshes");
        MeshSerializer meshes(Logging);
        ASSERT_TRUE(meshes.WriteToFile((Root / "meshes" / name).generic_string(), mesh));
    }

    std::vector<CookDiagnostic> DecalWarnings()
    {
        const std::optional<DocumentCookInput> input = CollectDocumentCookInput(Document, Root, 16.0, Logging);
        if (!input.has_value())
            return {};
        std::vector<CookDiagnostic> warnings = input->Snapshot().BrushDiagnostics;
        std::erase_if(warnings, [](const CookDiagnostic& diagnostic) { return diagnostic.Rule != "brush.material.decal"; });
        return warnings;
    }

    fs::path Root;
    LoggingProvider Logging;
    EditorDocument Document{ Logging };
};
}

TEST_F(DecalMaterialCookTest, ABrushPaintedWithOneIsWarnedOfByName)
{
    Box({ 0, 0, 0 }, 0);
    EXPECT_TRUE(DecalWarnings().empty());

    const EntityId painted = Box({ 5, 0, 0 }, 1);
    const std::vector<CookDiagnostic> warnings = DecalWarnings();
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_EQ(warnings[0].Severity, CookDiagnosticSeverity::Warning);
    EXPECT_TRUE(warnings[0].Message.starts_with(EntityLabel(Document, painted))) << warnings[0].Message;
}

TEST_F(DecalMaterialCookTest, ALevelWhoseDefaultMaterialIsOneIsWarnedOf)
{
    Box({ 0, 0, 0 }, 0);
    Document.SetDefaultMaterial(kSticker);
    EXPECT_EQ(DecalWarnings().size(), 1u);
}

TEST_F(DecalMaterialCookTest, ABrushFaceThatWearsOneIsLeftOutOfWhatNeighboursBakeAgainst)
{
    Box({ 0, 0, 0 }, 0);
    const std::size_t whole = CollectBakeHalo(Document, Root, Logging).Triangles.size();
    Box({ 5, 0, 0 }, 2);
    EXPECT_EQ(CollectBakeHalo(Document, Root, Logging).Triangles.size(), whole + whole - 4);
}

TEST_F(DecalMaterialCookTest, APlacedMeshsDecalSectionIsReadFromItsMaterialAndDoesNotOcclude)
{
    WriteMeshOfTwoCoincidentSections("panel.smesh");
    RuntimeAssets assets(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    (void)ScanAssetsDirectory(Root.generic_string(), assets.Registry, assets.Assets.Kinds());
    const AssetLease mesh = assets.Assets.LoadLease("asset://meshes/panel.smesh", AssetType::StaticMesh);
    const AssetLease plain = assets.Assets.LoadLease(kPlain.Path, AssetType::Material);
    const AssetLease sticker = assets.Assets.LoadLease(kSticker.Path, AssetType::Material);
    ASSERT_TRUE(mesh.IsValid() && plain.IsValid() && sticker.IsValid());
    const MaterialHandle slots[] = { MaterialHandle::FromToken(plain.OpaqueToken()),
                                     MaterialHandle::FromToken(sticker.OpaqueToken()) };
    const EntityId panel = Document.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    Document.GetScene().GetRegistry().Components.AddComponent(
        panel, StaticMeshComponent{ .Mesh = StaticMeshHandle::FromToken(mesh.OpaqueToken()),
                                    .Materials = assets.MaterialSets.Acquire(slots) });

    EXPECT_EQ(CollectBakeHalo(Document, Root, Logging, &assets).Triangles.size(), 1u);
}

TEST(DecalMaterialBake, ASectionThatWearsOneDoesNotOcclude)
{
    MeshGeometry mesh;
    mesh.Vertices.resize(3);
    mesh.Indices = { 0, 1, 2, 0, 1, 2, 0, 1, 2 };
    mesh.Sections = { StaticMeshSection{ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 },
                      StaticMeshSection{ .IndexOffset = 3, .IndexCount = 6, .MaterialSlot = 1 } };
    const auto isDecal = [](const AssetRef& material) { return material.Path == kSticker.Path; };
    struct Case
    {
        std::vector<AssetRef> Slots;
        std::size_t Triangles;
    };
    for (const Case& c : { Case{ { kPlain, kPlain }, 3 }, Case{ { kPlain, kSticker }, 1 }, Case{ { kSticker, kPlain }, 2 },
                           Case{ { kSticker }, 0 }, Case{ {}, 3 } })
    {
        std::vector<BakeTriangle> occluders;
        GatherWorldTriangles(mesh, SectionsThatOcclude(mesh, c.Slots, isDecal), Mat4::Identity(), occluders);
        EXPECT_EQ(occluders.size(), c.Triangles);
    }
}

TEST(DecalMaterialBake, TurningAMaterialIntoOneMovesWhatOccludesAndTheDocument)
{
    DocumentCookSnapshot plain;
    plain.PassthroughScene = JsonValue(JsonValue::Object{});
    DocumentCookSnapshot painted = plain;
    painted.BrushFaceDecalMaterialPaths.insert(kSticker.Path);
    const auto fingerprints = [](const DocumentCookSnapshot& snapshot) {
        return ComputeDocumentCookFingerprints(snapshot, EditorSceneSerializers(), 16.0, {});
    };
    EXPECT_NE(fingerprints(plain).Occlusion, fingerprints(painted).Occlusion);
    EXPECT_NE(fingerprints(plain).Document, fingerprints(painted).Document);
    EXPECT_EQ(fingerprints(plain).Brush, fingerprints(painted).Brush);
}
