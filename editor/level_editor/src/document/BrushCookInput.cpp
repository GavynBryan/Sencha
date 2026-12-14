#include "BrushCookInput.h"
#include "brush/BrushWorkCounters.h"

#include "EditorScene.h"
#include "SceneBrushWalk.h"
#include "brush/BrushCleanup.h"
#include "brush/BrushLightmapCharts.h"
#include "brush/BrushOps.h"
#include "brush/BrushTessellation.h"
#include "brush/FaceMaterial.h"

#include <algorithm>
#include <span>
#include <unordered_map>

CookBrushGeometry CollectBrushGeometry(const BrushMesh& mesh,
                                       const Transform3f& transform,
                                       const AssetRef& levelDefault,
                                       CookChartSet* charts,
                                       float chartConeDegrees,
                                       float luxelSize,
                                       BrushCollinearVertices collinear)
{
    // Chart ids are per-brush from the generator; offset by the running
    // document-global count so every chart in the cook is distinct.
    BrushChartSet brushCharts;
    std::uint32_t chartBase = 0;
    if (charts != nullptr)
    {
        brushCharts = BuildBrushLightmapCharts(mesh, transform, chartConeDegrees, luxelSize);
        chartBase = static_cast<std::uint32_t>(charts->Extents.size());
    }

    CookBrushGeometry brush;
    brush.WorldBounds = Aabb3d::Empty();

    BrushTessellate(mesh, transform,
        [&](std::uint32_t faceIndex, const FaceMaterial& material,
            std::span<const BrushTriVertex> triangles) {
            CookFace face;
            face.Material = EffectiveMaterial(material, levelDefault);
            face.Triangles.reserve(triangles.size());
            const BrushLightmapChart* chart = nullptr;
            if (charts != nullptr && faceIndex < brushCharts.FaceChart.size())
            {
                const std::uint32_t local = brushCharts.FaceChart[faceIndex];
                chart = &brushCharts.Charts[local];
                face.Chart = chartBase + local;
                face.ChartUv.reserve(triangles.size());
            }
            for (const BrushTriVertex& v : triangles)
            {
                face.Triangles.push_back(StaticMeshVertex{
                    .Position = v.Position,
                    .Normal = v.Normal,
                    .Uv0 = v.Uv,
                    .Tangent = Vec4{},
                });
                if (chart != nullptr)
                    face.ChartUv.push_back(BrushChartUv(*chart, v.Position));
                brush.WorldBounds.ExpandToInclude(v.Position);
            }
            brush.Faces.push_back(std::move(face));
        },
        collinear);

    if (charts != nullptr)
        for (const BrushLightmapChart& chart : brushCharts.Charts)
            charts->Extents.push_back(Vec2d{ chart.UvMax.X - chart.UvMin.X,
                                             chart.UvMax.Y - chart.UvMin.Y });
    return brush;
}

std::vector<CookBrushGeometry> CollectCookBrushes(const EditorScene& scene,
                                                  const AssetRef& levelDefault,
                                                  CookChartSet* charts,
                                                  float chartConeDegrees,
                                                  float luxelSize,
                                                  const BrushEvaluationPolicy& policy,
                                                  std::vector<CookBrushFailure>* failures,
                                                  const CookBrushCleanupInput* cleanup,
                                                  std::vector<CookBrushCleanupNote>* notes)
{
    ++BrushWorkCounters::Frame().CookCollects;
    std::vector<CookBrushGeometry> brushes;
    const bool cleaning = cleanup != nullptr && cleanup->Steps.Any();
    // Cleaning: every piece in world space, with its entity, before any of
    // them is charted or tessellated.
    std::vector<EntityId> owners;
    std::vector<BrushMesh> pieces;
    // For hidden faces: which of them are rooms, what each was placed from, and the rooms' air.
    std::vector<std::uint8_t> isRoom;
    std::vector<PlacedBrush> placed;
    std::vector<PlacedBrush> air;

    // Renderers pass skipLocked=false; the cook follows suit — a locked brush is
    // still part of the level geometry, locking is an editing affordance only.
    // Pieces are visited in entity order then ordinal order, so the output is
    // deterministic for a given document.
    for (EntityId entity : scene.GetAllEntities())
    {
        if (!scene.IsEntityEffectivelyVisible(entity) || scene.TryGetBrush(entity) == nullptr)
            continue;
        const BrushEvaluated* evaluated = scene.TryGetBrushPieces(entity, policy);
        const Transform3f* transform = scene.TryGetWorldTransform(entity);
        if (evaluated == nullptr || transform == nullptr)
            continue;
        if (evaluated->Status != BrushEvaluationStatus::Ok && failures != nullptr)
            failures->push_back(CookBrushFailure{ entity, evaluated->FailedModifier, std::nullopt });
        // An open brush the cutters reach cooks uncut, as it shows; any other
        // spoiled cut is input the cook cannot honour.
        if (const BrushCutReport* cut = scene.Cuts().ReportOf(entity);
            cut != nullptr && failures != nullptr
            && (BrushCutReportIsError(*cut) || cut->Status == SolidBooleanStatus::OverBudget))
            failures->push_back(CookBrushFailure{ entity, 0, *cut });
        const BrushRecord* record = scene.TryGetBrushRecord(entity);
        const bool room = record != nullptr && record->FacesInward;
        if (cleaning && room)
            if (const BrushEvaluated* uncut = UncutPieces(scene, entity, policy))
                for (const BrushPiece& piece : uncut->Pieces)
                    air.push_back(PlacedBrush{ piece.Mesh, PieceWorldTransform(*transform, piece) });
        for (const BrushPiece& piece : evaluated->Pieces)
        {
            if (!Admits(BrushRoleFilter::Solids, evaluated->Meshes[piece.MeshIndex].Role))
                continue;
            if (cleaning)
            {
                BrushMesh world;
                BrushOps::AppendRebased(world, Transform3f::Identity(), *piece.Mesh,
                                        PieceWorldTransform(*transform, piece));
                // Effective materials, so cleanup compares what the faces draw.
                for (BrushFace& face : world.Faces)
                    face.Material.Material = EffectiveMaterial(face.Material, levelDefault);
                if (!world.Faces.empty())
                {
                    owners.push_back(entity);
                    isRoom.push_back(room ? 1 : 0);
                    placed.push_back(PlacedBrush{ piece.Mesh, PieceWorldTransform(*transform, piece) });
                    pieces.push_back(std::move(world));
                }
                continue;
            }
            CookBrushGeometry brush = CollectBrushGeometry(
                *piece.Mesh, PieceWorldTransform(*transform, piece), levelDefault, charts,
                chartConeDegrees, luxelSize);
            // An all-faces-deleted brush yields no geometry; drop it so it never
            // becomes an empty cell assignment.
            if (!brush.Faces.empty())
                brushes.push_back(std::move(brush));
        }
    }
    if (!cleaning)
        return brushes;

    const CookBrushCleanup& steps = cleanup->Steps;
    const auto note = [&](CookBrushCleanupNote added) {
        if (notes == nullptr)
            return;
        const auto same = [&](const CookBrushCleanupNote& n) {
            return n.What == added.What && n.Entity == added.Entity && n.Other == added.Other;
        };
        if (std::ranges::none_of(*notes, same))
            notes->push_back(added);
    };
    if (steps.RemoveHiddenFaces)
    {
        // Keyed as SameAsset compares: by id where there is one.
        std::unordered_map<std::string, bool> opaqueMaterial;
        const auto opaque = [&](const AssetRef& material) {
            if (!cleanup->Opaque)
                return false;
            const auto [at, added] = opaqueMaterial.try_emplace(
                material.Id.IsValid() ? AssetIdToString(material.Id) : material.Path, false);
            if (added)
                at->second = cleanup->Opaque(material);
            return at->second;
        };
        std::vector<std::uint8_t> occludes(pieces.size(), 0);
        for (std::size_t p = 0; p < pieces.size(); ++p)
            occludes[p] = std::ranges::all_of(pieces[p].Faces, [&](const BrushFace& face) {
                return opaque(face.Material.Material);
            }) ? 1 : 0;
        const HiddenFacesResult hidden = RemoveHiddenFaces(pieces, occludes, policy.MaxCutTriangles,
                                                           RoomsOfPieces{ isRoom, placed, air });
        for (const HiddenFaceConflict& conflict : hidden.Conflicts)
            if (owners[conflict.Piece] != owners[conflict.Other])
                note({ CookBrushCleanupNote::Kind::DrawnTwice, owners[conflict.Piece], owners[conflict.Other] });
        for (const std::uint32_t piece : hidden.Unsolved)
            note({ CookBrushCleanupNote::Kind::Uncleaned, owners[piece], {} });
    }
    if (steps.MergeRedundantFaces)
        for (BrushMesh& mesh : pieces)
            (void)MergeRedundantFaces(mesh);
    if (steps.ResolveTJunctions)
        (void)ResolveTJunctions(pieces);

    for (const BrushMesh& mesh : pieces)
    {
        if (mesh.Faces.empty())
            continue; // buried whole
        CookBrushGeometry brush = CollectBrushGeometry(mesh, Transform3f::Identity(), levelDefault, charts,
                                                       chartConeDegrees, luxelSize, BrushCollinearVertices::Keep);
        if (!brush.Faces.empty())
            brushes.push_back(std::move(brush));
    }
    return brushes;
}
