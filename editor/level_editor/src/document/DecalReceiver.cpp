#include "DecalReceiver.h"

#include <assets/cook/MeshCook.h>
#include <assets/static_mesh/MeshTriangles.h>
#include <assets/static_mesh/MeshValidation.h>

#include <algorithm>
#include <map>
#include <utility>

namespace
{
    // Decals of one material that follow one another, drawn by one section.
    struct DecalRun
    {
        const DecalPlacement* First = nullptr;
        std::vector<StaticMeshVertex> Vertices;
        std::vector<std::uint32_t> Indices;
    };

    void AppendToRuns(std::vector<DecalRun>& runs, const DecalCut& cut)
    {
        if (runs.empty() || runs.back().First->Material != cut.Decal->Material)
            runs.push_back({ .First = cut.Decal, .Vertices = {}, .Indices = {} });
        DecalRun& run = runs.back();
        const auto first = static_cast<std::uint32_t>(run.Vertices.size());
        run.Vertices.insert(run.Vertices.end(), cut.Geometry->Vertices.begin(), cut.Geometry->Vertices.end());
        for (const std::uint32_t index : cut.Geometry->Indices)
            run.Indices.push_back(first + index);
    }

    DecalMeshPart MeshOfRuns(std::int32_t order, std::span<DecalRun> runs)
    {
        DecalMeshPart part{ .Order = order, .Geometry = {}, .Slots = {} };
        for (DecalRun& run : runs)
        {
            WeldIdenticalVertices(run.Vertices, run.Indices);
            AppendMeshSection(part.Geometry, run.Vertices, run.Indices, static_cast<std::uint32_t>(part.Slots.size()));
            part.Slots.push_back(run.First);
        }
        RecomputeMeshBounds(part.Geometry);
        return part;
    }
}

bool MayLieOn(const DecalPlacement& decal, const DecalReceiver& receiver)
{
    const bool isForReceiver =
        decal.OnlyOnMesh.IsValid() ? receiver.PlacedMesh == decal.OnlyOnMesh : !receiver.MovedByPhysics;
    return isForReceiver && receiver.LocalBounds.Intersects(BoundsInSurfaceSpace(decal.Box, receiver.ToWorld));
}

DecalGeometry CutOutOf(const DecalReceiver& receiver, const MeshTriangles& triangles, const DecalPlacement& decal)
{
    CopiedTriangles nearby;
    triangles.AppendMeeting(BoundsInSurfaceSpace(decal.Box, receiver.ToWorld), receiver.Sections, nearby);
    return ClipToDecalBox({ .Vertices = nearby.Vertices, .Indices = nearby.Indices, .ToWorld = receiver.ToWorld },
                          decal.Box);
}

std::vector<DecalMeshPart> MeshesOfDecals(std::span<const DecalCut> cuts)
{
    std::map<std::int32_t, std::vector<DecalRun>> runsByOrder;
    for (const DecalCut& cut : cuts)
        AppendToRuns(runsByOrder[cut.Decal->Order], cut);

    std::vector<DecalMeshPart> parts;
    for (auto& [order, runs] : runsByOrder)
        for (std::span<DecalRun> left = runs; !left.empty();)
        {
            const std::size_t count = std::min(left.size(), kMaxMeshSections);
            parts.push_back(MeshOfRuns(order, left.first(count)));
            left = left.subspan(count);
        }
    return parts;
}
