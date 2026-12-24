#include "LevelWithMeshesFixture.h"
#include "../support/LooseContent.h"
#include "../support/CookedContent.h"

#include "../support/QuadGltf.h"
#include "../support/ScopedEnv.h"

#include "document/CookSourceFiles.h"
#include "document/DocumentCook.h"
#include "document/DocumentCookSnapshot.h"
#include "document/PlacedMeshes.h"

#include <assets/cook/ContentImporters.h>
#include <assets/cook/ImportOnDemand.h>
#include <render/PointLightComponent.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <vector>

using CookSourceFilesTest = LevelWithMeshesTest;
using namespace QuadGltfText;

TEST_F(CookSourceFilesTest, AMeshAndAMaterialAreReadOnceAndKept)
{
    WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(1));
    ScanContent();
    CookSourceFiles files(Root, Logging);
    const auto mesh = files.FindMesh(Assets.Registry, "asset://meshes/panel.smesh");
    const MaterialDescription* material = files.FindMaterial(kSticker);
    ASSERT_TRUE(mesh != nullptr && material != nullptr);

    std::filesystem::remove(Root / "meshes/panel.smesh");
    std::filesystem::remove(Root / "materials/sticker.smat");
    EXPECT_EQ(files.FindMesh(Assets.Registry, "asset://meshes/panel.smesh"), mesh);
    EXPECT_EQ(files.FindMaterial(kSticker), material);
}

TEST_F(CookSourceFilesTest, AMeshThatCannotBeReadIsReportedOnce)
{
    CookSourceFiles files(Root, Logging);
    EXPECT_EQ(files.FindMesh(Assets.Registry, "asset://meshes/gone.smesh"), nullptr);
    EXPECT_EQ(files.FindMesh(Assets.Registry, "asset://meshes/gone.smesh"), nullptr);
    EXPECT_EQ(Log->Count(LogLevel::Error, "asset://meshes/gone.smesh"), 1u);
}

// A source of one mesh is named by its file, one of several by each of its nodes too.
TEST_F(CookSourceFilesTest, AnImportedMeshIsReadFromTheFileItWasCookedTo)
{
    WriteText("meshes/panel.gltf", QuadGltf(kQuadMeshNoTangents));
    WriteText("meshes/pair.gltf",
              QuadGltf(kQuadMeshNoTangents, R"([{"name":"Left","mesh":0},{"name":"Right","mesh":0}])"));
    ContentImporterSet importers;
    ASSERT_TRUE(ImportAndMount(Root.generic_string(), importers.Registry(), Assets.Registry, Logging));
    for (const char* mesh : { "asset://meshes/panel.gltf", "asset://meshes/pair.gltf#Left",
                              "asset://meshes/pair.gltf#Right" })
        PlaceMesh(Transform3f::Identity(), mesh, { kPlain });

    CookSourceFiles files(Root, Logging);
    const std::vector<PlacedMesh> placed = CollectPlacedMeshes(Document, &Assets, files);
    ASSERT_EQ(placed.size(), 3u);
    for (const PlacedMesh& mesh : placed)
        EXPECT_EQ(mesh.Geometry->Vertices.size(), 4u);
}

TEST_F(CookSourceFilesTest, EveryPlacedCopyAndEveryCollectionShareOneReading)
{
    WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(1));
    PlaceMesh(Transform3f::Translation({ 0, 0, 0 }), "asset://meshes/panel.smesh", { kPlain });
    PlaceMesh(Transform3f::Translation({ 3, 0, 0 }), "asset://meshes/panel.smesh", { kPlain });
    PointLightComponent light;
    light.BakeContribution = LightBakeContribution::Direct;
    Document.GetScene().GetRegistry().Components.AddComponent(Document.GetScene().CreateEntity(Vec3d{ 0, 0, 2 }), light);

    CookSourceFiles files(Root, Logging);
    EXPECT_EQ(CollectBakeHalo(Document, files, &Assets).Triangles.size(), 2u);
    std::filesystem::remove(Root / "meshes/panel.smesh");
    const std::optional<DocumentCookInput> input = CollectDocumentCookInput(Document, files, 16.0, Logging, &Assets);
    ASSERT_TRUE(input.has_value());
    const std::vector<LightmapPlacement>& placements = input->Snapshot().Placements;
    ASSERT_EQ(placements.size(), 2u);
    EXPECT_EQ(placements[0].Geometry, placements[1].Geometry);
}

TEST_F(CookSourceFilesTest, WhatTheProjectLacksIsReadFromTheEnginesContent)
{
    const std::filesystem::path project = Root;
    const std::filesystem::path engine = project.string() + "_engine";
    Root = engine;
    WriteText("materials/shipped.smat", R"({ "version": 2, "alpha_mode": "decal" })");
    WriteText("materials/plain.smat", R"({ "version": 2, "alpha_mode": "decal" })");
    WriteMesh("meshes/shipped.smesh", TriangleDrawnBySections(1));
    Root = project;
    const ScopedEnv engineRoot("SENCHA_ENGINE_CONTENT", engine.string().c_str());
    (void)ScanAssetsDirectory(engine.generic_string(), Assets.Registry, Assets.Assets.Kinds());

    CookSourceFiles files(Root, Logging);
    EXPECT_TRUE(files.IsDecal({ AssetType::Material, "asset://materials/shipped.smat" }));
    EXPECT_NE(files.FindMesh(Assets.Registry, "asset://meshes/shipped.smesh"), nullptr);
    EXPECT_FALSE(files.IsDecal(kPlain)) << "the project's own file comes first";
    std::filesystem::remove_all(engine);
}
