#pragma once

// A level in a content folder of its own, for tests that place meshes and brushes and cook them.

#include "../support/CapturedLog.h"
#include "../support/LooseContent.h"

#include "brush/BrushOps.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"

#include <assets/runtime/RuntimeAssets.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <assets/static_mesh/MeshSerializer.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <render/StaticMeshComponent.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class LevelWithMeshesTest : public ::testing::Test
{
protected:
    inline static const AssetRef kPlain{ AssetType::Material, "asset://materials/plain.smat" };
    inline static const AssetRef kSticker{ AssetType::Material, "asset://materials/sticker.smat" };

    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Log = &Logging.AddSink<CapturedLog>();
        Root = std::filesystem::temp_directory_path()
            / ("sencha_level_meshes_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        std::filesystem::remove_all(Root);
        WriteText("materials/plain.smat", R"({ "version": 2 })");
        WriteText("materials/sticker.smat", R"({ "version": 2, "alpha_mode": "decal" })");
        Document.SetDefaultMaterial(kPlain);
    }

    void TearDown() override
    {
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }

    void WriteText(std::string_view relative, std::string_view text)
    {
        const std::filesystem::path path = Root / relative;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path) << text;
    }

    void WriteMesh(std::string_view relative, const MeshGeometry& mesh)
    {
        const std::filesystem::path path = Root / relative;
        std::filesystem::create_directories(path.parent_path());
        ASSERT_TRUE(MeshSerializer(Logging).WriteToFile(path.generic_string(), mesh));
    }

    void ScanContent() { (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds()); }

    // Kept for the test, so the handle stays good.
    std::uint64_t TokenOf(std::string_view path, AssetType type)
    {
        ScanContent();
        AssetLease& lease = Leases.emplace_back(Assets.Assets.LoadLease(path, type));
        EXPECT_TRUE(lease.IsValid()) << path;
        return lease.OpaqueToken();
    }

    MaterialHandle Material(const AssetRef& material)
    {
        return MaterialHandle::FromToken(TokenOf(material.Path, AssetType::Material));
    }

    EntityId PlaceMesh(const Transform3f& transform, std::string_view meshPath, std::vector<AssetRef> slotMaterials)
    {
        std::vector<MaterialHandle> slots;
        for (const AssetRef& material : slotMaterials)
            slots.push_back(Material(material));
        const EntityId entity = Document.GetScene().CreateEntity(transform, "Mesh");
        Document.GetScene().GetRegistry().Components.AddComponent(
            entity,
            StaticMeshComponent{ .Mesh = StaticMeshHandle::FromToken(TokenOf(meshPath, AssetType::StaticMesh)),
                                 .Materials = Assets.MaterialSets.Acquire(slots) });
        Document.GetScene().RefreshDerivedTransforms();
        return entity;
    }

    // A box whose first `stickerFaces` faces wear the decal material and whose others name none.
    EntityId Box(Vec3d center, std::size_t stickerFaces = 0, Vec3d halfExtents = { 1, 1, 1 })
    {
        BrushMesh mesh = BrushOps::MakeBox(halfExtents);
        for (std::size_t face = 0; face < stickerFaces; ++face)
            mesh.Faces[face].Material.Material = kSticker;
        const EntityId box = Document.GetScene().CreateBrushFromMesh(Transform3f::Translation(center), std::move(mesh));
        Document.GetScene().RefreshDerivedTransforms();
        return box;
    }

    // A right triangle of 1 m legs at z 0 facing +Z and filling its lightmap sheet, drawn once for each section.
    static MeshGeometry TriangleDrawnBySections(std::uint32_t sections)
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
        mesh.LocalBounds = Aabb3d::FromMinMax(Vec3d(0, 0, 0), Vec3d(1, 1, 0));
        for (std::uint32_t slot = 0; slot < sections; ++slot)
        {
            mesh.Sections.push_back(StaticMeshSection{ .IndexOffset = slot * 3, .IndexCount = 3, .VertexCount = 3,
                                                       .MaterialSlot = slot });
            mesh.Indices.insert(mesh.Indices.end(), { 0, 1, 2 });
        }
        return mesh;
    }

    std::filesystem::path Root;
    LoggingProvider Logging;
    CapturedLog* Log = nullptr;
    RuntimeAssets Assets{ Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{} };
    std::vector<AssetLease> Leases;
    EditorDocument Document{ Logging };
};
