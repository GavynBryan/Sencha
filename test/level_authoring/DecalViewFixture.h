#pragma once

// A level with decals as Kyusu's solid view draws it.

#include "../support/SolidViewWithoutGpu.h"
#include "../level_cook/DecalLevelFixture.h"

#include <assets/static_mesh/MeshTriangles.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <cstddef>
#include <map>
#include <utility>
#include <vector>

class DecalViewTest : public DecalLevelTest, protected SolidViewWithoutGpu
{
protected:
    DecalViewTest() : SolidViewWithoutGpu(DecalLevelTest::Assets, DecalLevelTest::Logging) {}

    void SetUp() override
    {
        DecalLevelTest::SetUp();
        WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(1));
        ScanContent();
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

    void BuildView(const PendingPlacement* pending = nullptr)
    {
        World& world = Document.GetScene().GetRegistry().Components;
        Document.GetScene().RefreshDerivedTransforms();
        std::map<EntityId, StaticMeshHandle> cooked;
        for (const EntityId panel : Panels)
            if (StaticMeshComponent* component = world.TryGet<StaticMeshComponent>(panel))
                cooked[panel] = std::exchange(component->Mesh, PanelMesh);
        View.Build(Document, nullptr, pending);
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

    std::vector<EntityId> Panels;
    StaticMeshHandle PanelMesh;
};
