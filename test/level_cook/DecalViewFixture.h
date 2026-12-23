#pragma once

// A level with decals as Kyusu's solid view draws it, without a GPU: each mesh it bakes is kept to be looked at.

#include "DecalLevelFixture.h"

#include "render/SceneRenderQueueBuilder.h"

#include <assets/static_mesh/MeshTriangles.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <utility>
#include <vector>

class DecalViewTest : public DecalLevelTest
{
protected:
    void SetUp() override
    {
        DecalLevelTest::SetUp();
        WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(1));
    }

    static GpuStaticMesh ResidentOf(const MeshGeometry& geometry)
    {
        GpuStaticMesh mesh;
        mesh.LocalBounds = geometry.LocalBounds;
        mesh.Sections = geometry.Sections;
        return mesh;
    }

    StaticMeshHandle Bake(const MeshGeometry& geometry)
    {
        const StaticMeshHandle mesh = Meshes.Adopt(std::format("baked/{}", Baked.size()), ResidentOf(geometry));
        Baked.emplace(mesh.ToToken(), geometry);
        return mesh;
    }

    // A panel the view draws too, from a mesh cache a headless level does not have.
    EntityId Panel(const Transform3f& at)
    {
        const EntityId panel = PlaceMesh(at, "asset://meshes/panel.smesh", { kPlain });
        const MeshGeometry geometry = TriangleDrawnBySections(1);
        PanelMesh = Meshes.Adopt("asset://meshes/panel.smesh", ResidentOf(geometry), MeshTriangles(geometry));
        Panels.push_back(panel);
        return panel;
    }

    void BuildView()
    {
        World& world = Document.GetScene().GetRegistry().Components;
        Document.GetScene().RefreshDerivedTransforms();
        std::map<EntityId, StaticMeshHandle> cooked;
        for (const EntityId panel : Panels)
            if (StaticMeshComponent* component = world.TryGet<StaticMeshComponent>(panel))
                cooked[panel] = std::exchange(component->Mesh, PanelMesh);
        View.Build(Document);
        for (const auto& [panel, mesh] : cooked)
            world.TryGet<StaticMeshComponent>(panel)->Mesh = mesh;
    }

    // Builds the view and returns how many decals it cut.
    std::size_t ClipsOfAFrame()
    {
        const std::size_t before = View.ShownDecals().ClipCount();
        BuildView();
        return View.ShownDecals().ClipCount() - before;
    }

    Decal& DecalOf(EntityId entity)
    {
        return *Document.GetScene().GetRegistry().Components.TryGet<Decal>(entity);
    }

    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    std::map<std::uint64_t, MeshGeometry> Baked;
    std::vector<EntityId> Panels;
    StaticMeshHandle PanelMesh;
    BrushBakeCache Bakes{ BrushBakeCache::Gpu{
        .Bake = [this](const MeshGeometry& geometry) { return Bake(geometry); },
        .Destroy = [this](StaticMeshHandle mesh) { Meshes.Destroy(mesh); },
        .Lease = [this](const AssetRef& material) { return Material(material); },
        .Release = [](MaterialHandle) {},
    } };
    SceneRenderQueueBuilder View{ Assets.Assets, Bakes, Meshes, Assets.Materials, Assets.MaterialSets, Logging };
};
