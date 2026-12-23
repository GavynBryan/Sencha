// What the cook makes of a decal material: it blocks no baked light and hides no surface, and a brush
// painted with one is named, since nothing lies behind it.

#include "LevelWithMeshesFixture.h"

#include "document/BakeTriangleGather.h"
#include "document/CookSourceFiles.h"
#include "document/DocumentBakeOcclusion.h"
#include "document/DocumentCook.h"
#include "document/DocumentCookFingerprints.h"
#include "document/DocumentCookRequest.h"
#include "document/DocumentCookSnapshot.h"
#include "document/EntityLabel.h"
#include "document/LinkCook.h"
#include "document/SectionsByMaterial.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

class DecalMaterialCookTest : public LevelWithMeshesTest
{
protected:
    std::vector<CookDiagnostic> DecalWarnings()
    {
        const std::optional<DocumentCookInput> input = CollectLevelCookInput(Document, Root, 16.0, Logging);
        if (!input.has_value())
            return {};
        std::vector<CookDiagnostic> warnings = input->Snapshot().AuthoringDiagnostics;
        std::erase_if(warnings, [](const CookDiagnostic& diagnostic) { return diagnostic.Rule != "brush.material.decal"; });
        return warnings;
    }
};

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
    CookSourceFiles files(Root, Logging);
    Box({ 0, 0, 0 }, 0);
    const std::size_t whole = CollectBakeHalo(Document, files).Triangles.size();
    Box({ 5, 0, 0 }, 2);
    EXPECT_EQ(CollectBakeHalo(Document, files).Triangles.size(), whole + whole - 4);
}

TEST_F(DecalMaterialCookTest, APlacedMeshsDecalSectionIsReadFromItsMaterialAndDoesNotOcclude)
{
    WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(2));
    PlaceMesh(Transform3f::Identity(), "asset://meshes/panel.smesh", { kPlain, kSticker });

    CookSourceFiles files(Root, Logging);
    EXPECT_EQ(CollectBakeHalo(Document, files, &Assets).Triangles.size(), 1u);
}

TEST_F(DecalMaterialCookTest, ASectionThatWearsOneDoesNotOcclude)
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
        std::vector<Triangle3d> occluders;
        GatherWorldTriangles(mesh, SectionsWithout(mesh, c.Slots, isDecal), Mat4::Identity(), occluders);
        EXPECT_EQ(occluders.size(), c.Triangles);
    }
}

TEST_F(DecalMaterialCookTest, TurningAMaterialIntoOneMovesWhatOccludesAndTheDocument)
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
