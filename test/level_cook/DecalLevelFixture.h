#pragma once

// A level with decals on walls and placed meshes, and what its cook makes of them.

#include "CookedSmapReaders.h"
#include "LevelWithMeshesFixture.h"

#include "document/DecalComponent.h"
#include "document/DocumentCook.h"
#include "document/EditorScene.h"

#include "../support/ReadBytes.h"

#include <assets/static_mesh/MeshLoader.h>
#include <core/assets/AssetPath.h>
#include <math/Quat.h>
#include <render/PointLightComponent.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

inline constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;
inline const Vec3d kOnWall{ 8, 8, 4 };

inline std::string PathOf(const JsonValue& reference)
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

inline float AreaOf(const MeshGeometry& mesh, const Transform3f& toWorld = Transform3f::Identity())
{
    float area = 0.0f;
    const auto corner = [&](std::size_t i) { return toWorld.TransformPoint(mesh.Vertices[mesh.Indices[i]].Position); };
    for (std::size_t first = 0; first + 2 < mesh.Indices.size(); first += 3)
        area += (corner(first + 1) - corner(first)).Cross(corner(first + 2) - corner(first)).Magnitude() * 0.5f;
    return area;
}

class DecalLevelTest : public LevelWithMeshesTest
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
