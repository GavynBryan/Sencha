#include "BrushCookInput.h"
#include "brush/BrushWorkCounters.h"

#include "BrushComponents.h"
#include "EditorDocument.h"
#include "EditorScene.h"
#include "SceneBrushWalk.h"
#include "brush/BrushCleanup.h"
#include "brush/BrushLightmapCharts.h"
#include "brush/BrushOps.h"
#include "brush/BrushTessellation.h"
#include "brush/BrushValidation.h"
#include "brush/FaceMaterial.h"

#include <assets/cook/CollisionShapeCook.h>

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

namespace
{
    // The group id Detail cleans in; a level's own groups follow it.
    constexpr std::uint32_t kDetailCleanupGroup = 1;

    // A piece in its world placement, and where its brush asked it to go.
    struct CookPiece
    {
        EntityId         Owner;
        const BrushMesh* Mesh = nullptr;
        Transform3f      ToWorld;
        // Absent: the piece cooks as drawn and touches nothing.
        std::optional<CleanupMembership> Cleanup;
        bool Drawn = true;
        bool CollidesAsDrawn = true;
    };

    class NoteSink
    {
    public:
        explicit NoteSink(std::vector<CookBrushNote>* notes) : Notes(notes) {}

        void operator()(CookBrushNote added) const
        {
            if (Notes == nullptr)
                return;
            const auto same = [&](const CookBrushNote& n) {
                return n.What == added.What && n.Entity == added.Entity && n.Other == added.Other;
            };
            if (std::ranges::none_of(*Notes, same))
                Notes->push_back(added);
        }

    private:
        std::vector<CookBrushNote>* Notes;
    };

    std::optional<CleanupMembership> MembershipOf(const BrushCookSettings& settings, const EditorDocument& document,
                                                  EntityId entity, const NoteSink& note)
    {
        switch (settings.Cleanup)
        {
        case BrushCleanup::Main: return CleanupMembership{};
        case BrushCleanup::Detail: return CleanupMembership{ kDetailCleanupGroup, true };
        case BrushCleanup::None: return std::nullopt;
        case BrushCleanup::Group: break;
        }
        const CleanupGroup* group = document.FindCleanupGroup(settings.Group);
        if (group == nullptr)
        {
            note({ CookBrushNote::Kind::UnknownGroup, entity, {} });
            return CleanupMembership{};
        }
        return CleanupMembership{ kDetailCleanupGroup + group->Id.Value, group->TrimsAgainstMain };
    }

    // The brush's box in its own frame, or the convex hull of its vertices in
    // world space; nullopt when it has no such shape.
    std::optional<CookBrushGeometry> SimplifiedCollision(BrushCollision shape, const BrushEvaluated& evaluated,
                                                         const Transform3f& entityWorld, const AssetRef& levelDefault)
    {
        Aabb3d local = Aabb3d::Empty();
        std::vector<Vec3d> world;
        for (const BrushPiece& piece : evaluated.Pieces)
        {
            if (!Admits(BrushRoleFilter::Solids, evaluated.Meshes[piece.MeshIndex].Role))
                continue;
            const BrushMesh& mesh = *piece.Mesh;
            if (!BrushIsClosed(mesh) || BrushWindsInward(mesh))
                return std::nullopt;
            const Transform3f toWorld = PieceWorldTransform(entityWorld, piece);
            for (const BrushFace& face : mesh.Faces)
                for (const std::uint32_t v : face.Loop)
                {
                    local.ExpandToInclude(piece.Placement.TransformPoint(mesh.Vertices[v].Position));
                    world.push_back(toWorld.TransformPoint(mesh.Vertices[v].Position));
                }
        }
        if (world.empty())
            return std::nullopt;
        if (shape == BrushCollision::Box)
            return CollectBrushGeometry(BrushOps::MakeBox((local.Max - local.Min) * 0.5f),
                                        entityWorld * Transform3f::Translation((local.Min + local.Max) * 0.5f),
                                        levelDefault);

        const std::vector<Vec3d> hull = CookConvexHullTriangles(world);
        if (hull.empty())
            return std::nullopt;
        CookBrushGeometry brush;
        brush.WorldBounds = Aabb3d::Empty();
        CookFace& face = brush.Faces.emplace_back();
        face.Material = levelDefault;
        for (std::size_t i = 0; i + 2 < hull.size(); i += 3)
        {
            const Vec3d normal = (hull[i + 1] - hull[i]).Cross(hull[i + 2] - hull[i]).Normalized();
            for (std::size_t corner = i; corner < i + 3; ++corner)
            {
                face.Triangles.push_back(StaticMeshVertex{ .Position = hull[corner], .Normal = normal });
                brush.WorldBounds.ExpandToInclude(hull[corner]);
            }
        }
        return brush;
    }

    // One stream: `pieces` cleaned among themselves by their groups when
    // `cleanup` asks, then tessellated in their order. Only the drawn stream
    // reports what the cleanup found about what is seen; the collision stream
    // reports a brush it could not clean only when the drawn stream lacks it.
    std::vector<CookBrushGeometry> CookStream(std::span<const CookPiece* const> pieces, bool drawnStream,
                                              const AssetRef& levelDefault, CookChartSet* charts,
                                              float chartConeDegrees, float luxelSize, std::uint64_t maxCutTriangles,
                                              const CookBrushCleanupInput* cleanup, const NoteSink& note)
    {
        std::vector<CookBrushGeometry> brushes;
        const auto asDrawn = [&](const CookPiece& piece) {
            CookBrushGeometry brush =
                CollectBrushGeometry(*piece.Mesh, piece.ToWorld, levelDefault, charts, chartConeDegrees, luxelSize);
            // An all-faces-deleted brush yields no geometry; drop it so it never
            // becomes an empty cell assignment.
            if (!brush.Faces.empty())
                brushes.push_back(std::move(brush));
        };
        if (cleanup == nullptr || !cleanup->Steps.Any())
        {
            for (const CookPiece* piece : pieces)
                asDrawn(*piece);
            return brushes;
        }

        // Every cleaned piece in world space, with its entity, before any of
        // them is charted or tessellated; kept in `pieces` order with the ones
        // that cook as drawn.
        std::vector<EntityId> owners;
        std::vector<bool> drawn;
        std::vector<BrushMesh> world;
        std::vector<HiddenFacePiece> facts;
        std::vector<std::optional<std::uint32_t>> slot;
        for (const CookPiece* piece : pieces)
        {
            slot.emplace_back();
            if (!piece->Cleanup.has_value())
                continue;
            BrushMesh placed;
            BrushOps::AppendRebased(placed, Transform3f::Identity(), *piece->Mesh, piece->ToWorld);
            // Effective materials, so cleanup compares what the faces draw.
            for (BrushFace& face : placed.Faces)
                face.Material.Material = EffectiveMaterial(face.Material, levelDefault);
            if (placed.Faces.empty())
                continue;
            slot.back() = static_cast<std::uint32_t>(world.size());
            owners.push_back(piece->Owner);
            drawn.push_back(piece->Drawn);
            facts.push_back(HiddenFacePiece{ { piece->Mesh, piece->ToWorld }, {}, *piece->Cleanup });
            world.push_back(std::move(placed));
        }

        const CookBrushCleanup& steps = cleanup->Steps;
        if (steps.RemoveHiddenFaces)
        {
            // Keyed as SameAsset compares: by id where there is one.
            std::unordered_map<std::string, FaceSight> sightOf;
            const auto sight = [&](const AssetRef& material) {
                if (!cleanup->Sight)
                    return FaceSight{};
                const auto [at, added] =
                    sightOf.try_emplace(material.Id.IsValid() ? AssetIdToString(material.Id) : material.Path);
                if (added)
                    at->second = cleanup->Sight(material);
                return at->second;
            };
            for (std::size_t p = 0; p < world.size(); ++p)
                for (const BrushFace& face : world[p].Faces)
                    facts[p].Sight.push_back(sight(face.Material.Material));
            const HiddenFacesResult hidden = RemoveHiddenFaces(world, facts, maxCutTriangles);
            if (drawnStream)
            {
                for (const HiddenFaceConflict& conflict : hidden.Conflicts)
                    if (owners[conflict.Piece] != owners[conflict.Other])
                        note({ CookBrushNote::Kind::DrawnTwice, owners[conflict.Piece], owners[conflict.Other] });
                for (const std::uint32_t piece : hidden.Buried)
                    note({ CookBrushNote::Kind::Buried, owners[piece], {} });
            }
            for (const std::uint32_t piece : hidden.Unsolved)
                if (drawnStream || !drawn[piece])
                    note({ CookBrushNote::Kind::Uncleaned, owners[piece], {} });
        }
        if (steps.MergeRedundantFaces)
            for (BrushMesh& mesh : world)
                (void)MergeRedundantFaces(mesh);
        if (steps.ResolveTJunctions)
        {
            std::vector<CleanupMembership> groups;
            for (const HiddenFacePiece& piece : facts)
                groups.push_back(piece.Cleanup);
            (void)ResolveTJunctions(world, groups);
        }

        for (std::size_t i = 0; i < pieces.size(); ++i)
        {
            if (!pieces[i]->Cleanup.has_value())
            {
                asDrawn(*pieces[i]);
                continue;
            }
            if (!slot[i].has_value() || world[*slot[i]].Faces.empty())
                continue; // no faces, or buried whole
            CookBrushGeometry brush = CollectBrushGeometry(world[*slot[i]], Transform3f::Identity(), levelDefault,
                                                           charts, chartConeDegrees, luxelSize,
                                                           BrushCollinearVertices::Keep);
            if (!brush.Faces.empty())
                brushes.push_back(std::move(brush));
        }
        return brushes;
    }
}

BrushCookSettings CookSettingsOf(const World& world, EntityId entity)
{
    const BrushCookSettings* settings = world.TryGetIfRegistered<BrushCookSettings>(entity);
    return settings != nullptr ? *settings : BrushCookSettings{};
}

bool CooksToAnything(const BrushCookSettings& settings)
{
    return settings.VisibleInGame || settings.Collision != BrushCollision::None;
}

CookBrushStreams CollectCookBrushes(const EditorDocument& document,
                                    CookChartSet* charts,
                                    float chartConeDegrees,
                                    float luxelSize,
                                    const BrushEvaluationPolicy& policy,
                                    std::vector<CookBrushFailure>* failures,
                                    const CookBrushCleanupInput* cleanup,
                                    std::vector<CookBrushNote>* notes)
{
    ++BrushWorkCounters::Frame().CookCollects;
    const EditorScene& scene = document.GetScene();
    const AssetRef& levelDefault = document.GetDefaultMaterial();
    const World& world = scene.GetRegistry().Components;
    const NoteSink note(notes);
    std::vector<CookPiece> pieces;
    std::vector<CookBrushGeometry> shapes;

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

        const BrushCookSettings settings = CookSettingsOf(world, entity);
        if (!CooksToAnything(settings))
        {
            note({ CookBrushNote::Kind::Unseen, entity, {} });
            continue;
        }
        bool collidesAsDrawn = settings.Collision == BrushCollision::AsDrawn;
        if (settings.Collision == BrushCollision::Box || settings.Collision == BrushCollision::Hull)
        {
            if (std::optional<CookBrushGeometry> shape =
                    SimplifiedCollision(settings.Collision, *evaluated, *transform, levelDefault))
                shapes.push_back(std::move(*shape));
            else
            {
                note({ CookBrushNote::Kind::ShapeAsDrawn, entity, {} });
                collidesAsDrawn = true;
            }
        }
        const std::optional<CleanupMembership> membership =
            MembershipOf(settings, document, entity, note);
        for (const BrushPiece& piece : evaluated->Pieces)
            if (Admits(BrushRoleFilter::Solids, evaluated->Meshes[piece.MeshIndex].Role))
                pieces.push_back(CookPiece{ entity, piece.Mesh, PieceWorldTransform(*transform, piece), membership,
                                            settings.VisibleInGame, collidesAsDrawn });
    }

    const auto where = [&](auto keep) {
        std::vector<const CookPiece*> kept;
        for (const CookPiece& piece : pieces)
            if (keep(piece))
                kept.push_back(&piece);
        return kept;
    };
    const auto cook = [&](std::span<const CookPiece* const> stream, bool drawnStream, CookChartSet* streamCharts) {
        return CookStream(stream, drawnStream, levelDefault, streamCharts, chartConeDegrees, luxelSize,
                          policy.MaxCutTriangles, cleanup, note);
    };
    CookBrushStreams streams;
    streams.Render = cook(where([](const CookPiece& piece) { return piece.Drawn; }), true, charts);
    if (shapes.empty() && std::ranges::all_of(pieces, [](const CookPiece& p) { return p.Drawn && p.CollidesAsDrawn; }))
        return streams;
    streams.Collision = cook(where([](const CookPiece& piece) { return piece.CollidesAsDrawn; }), false, nullptr);
    streams.Collision->insert(streams.Collision->end(), std::make_move_iterator(shapes.begin()),
                              std::make_move_iterator(shapes.end()));
    return streams;
}
