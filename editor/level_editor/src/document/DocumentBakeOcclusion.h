#pragma once

#include "BakeTriangleGather.h"
#include "CellArtifactCook.h"
#include "DocumentCookSnapshot.h"

#include <assets/cook/BakeBvh.h>
#include <assets/cook/DirectLightBake.h>
#include <math/Mat.h>
#include <math/geometry/3d/Aabb3d.h>

#include <algorithm>
#include <span>
#include <utility>
#include <vector>

// The bake's world extent, the neighbor-zone occluders within probe-ray reach of
// it, and the linked halos that can change what it bakes. Only zones a bake ray
// could reach participate, so a neighbor edit outside reach does not restale this
// zone. Both the document fingerprint and the bake consume these same sets.
struct DocumentBakeExtent
{
    std::vector<const ProbeHaloZone*>  ReachableHalo;
    std::vector<const LinkedBakeHalo*> LinkedHalos;
    Aabb3d                             Bounds = Aabb3d::Empty();
};

// A probe ray can see anything through a link, so a zone with probe volumes takes
// every linked halo; a zone that only bakes a lightmap takes the halos that carry
// Direct light. Sorted by link id, then direction, whatever order they came in.
[[nodiscard]] inline std::vector<const LinkedBakeHalo*> SelectLinkedBakeHalos(
    const DocumentCookSnapshot& snapshot)
{
    std::vector<const LinkedBakeHalo*> selected;
    const bool probes = !snapshot.ProbeVolumes.empty();
    for (const LinkedBakeHalo& halo : snapshot.LinkedHalos)
        if (probes || !halo.DirectLights.empty())
            selected.push_back(&halo);
    std::ranges::sort(selected, [](const LinkedBakeHalo* a, const LinkedBakeHalo* b)
    {
        if (a->Link.Value != b->Link.Value)
            return a->Link.Value < b->Link.Value;
        return a->Direction < b->Direction;
    });
    return selected;
}

// Empty when nothing bakes: the occlusion assembly then adds no halo geometry and
// the bake follows no link, matching a bake with no neighbors.
[[nodiscard]] inline DocumentBakeExtent SelectDocumentBakeExtent(
    const DocumentCookSnapshot& snapshot)
{
    DocumentBakeExtent extent;
    if (!BakesLightmap(snapshot) && snapshot.ProbeVolumes.empty())
        return extent;
    extent.LinkedHalos = SelectLinkedBakeHalos(snapshot);
    const std::span<const ProbeHaloZone> halo = snapshot.Halo;
    if (halo.empty())
        return extent;

    for (const CookBrushGeometry& brush : snapshot.Brushes)
        extent.Bounds.ExpandToInclude(brush.WorldBounds);
    for (const LightmapPlacement& placement : snapshot.Placements)
        if (placement.CastsIntoBake)
            for (const StaticMeshVertex& vertex : placement.Geometry.Vertices)
                extent.Bounds.ExpandToInclude(
                    placement.ToWorld.TransformPoint(vertex.Position));
    for (const ProbeVolumeInput& volume : snapshot.ProbeVolumes)
        extent.Bounds.ExpandToInclude(volume.Grid.Bounds());
    extent.ReachableHalo = SelectProbeHaloZones(extent.Bounds, halo,
                                                snapshot.Lighting.Probe.MaxRayDistance);
    return extent;
}

// One occlusion BVH over every cell's world triangles plus placed meshes that
// cast into the bake and any neighbor-zone halo within reach. It serves both the
// direct-light and probe bakes: a light in one cell shadows onto its neighbors,
// and probe rays see the whole document plus reachable halo.
[[nodiscard]] inline BakeBvh BuildDocumentOcclusionBvh(
    const std::vector<PendingCellMesh>& meshes, const DocumentCookSnapshot& snapshot,
    const DocumentBakeExtent& extent)
{
    std::vector<BakeTriangle> occluders;
    for (const PendingCellMesh& pending : meshes)
        GatherWorldTriangles(pending.Geometry, Mat4::MakeTranslation(pending.Origin),
                             occluders);
    // Placed meshes occlude too (and shadow each other) unless authored out via
    // AffectsBakedLighting.
    for (const LightmapPlacement& placement : snapshot.Placements)
        if (placement.CastsIntoBake)
            GatherWorldTriangles(placement.Geometry, placement.ToWorld, occluders);

    BakeBvh bvh;
    bvh.Build(AssembleProbeBakeTriangles(std::move(occluders), extent.Bounds,
                                         snapshot.Halo,
                                         snapshot.Lighting.Probe.MaxRayDistance));
    return bvh;
}
