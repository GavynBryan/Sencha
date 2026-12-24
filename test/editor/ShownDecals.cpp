#include "ShownDecals.h"

#include "SolidViewWithoutGpu.h"

ShownDecals::ShownDecals(RuntimeAssets& assets, LoggingProvider& logging)
    : Solid(std::make_unique<SolidViewWithoutGpu>(assets, logging))
{
}

ShownDecals::~ShownDecals() = default;

Aabb3d ShownDecals::Bounds(const EditorDocument& document, const PendingPlacement* pending)
{
    Solid->View.Build(document, nullptr, pending);
    Aabb3d bounds = Aabb3d::Empty();
    for (const RenderQueueItem& item : Solid->View.BrushQueue().Decals())
        for (const StaticMeshVertex& vertex : Solid->Baked.at(item.Mesh.ToToken()).Vertices)
            bounds.ExpandToInclude(item.WorldMatrix.TransformPoint(vertex.Position));
    return bounds;
}
