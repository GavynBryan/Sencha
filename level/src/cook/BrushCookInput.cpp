#include "BrushCookInput.h"
#include "brush/BrushWorkCounters.h"

#include "document/BrushComponents.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/SceneBrushWalk.h"
#include "brush/BrushCleanup.h"
#include "brush/BrushLightmapCharts.h"
#include "brush/BrushOps.h"
#include "brush/BrushTessellation.h"
#include "brush/BrushValidation.h"
#include "brush/FaceMaterial.h"

#include <physics/CollisionShapeBuild.h>

#include <algorithm>
#include <deque>
#include <limits>
#include <span>
#include <string>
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
    // Box and Hull shapes clean among themselves: they take nothing from the
    // brushes around them.
    constexpr CleanupMembership kSimplifiedCollisionGroup{ std::numeric_limits<std::uint32_t>::max(), false };

    // A piece in its world placement, and where its brush asked it to go.
    struct CookPiece
    {
        EntityId         Owner;
        const BrushMesh* Mesh = nullptr;
        Transform3f      ToWorld;
        // Absent: the piece cooks as drawn and touches nothing.
        std::optional<CleanupMembership> Cleanup;
        bool Drawn = true;
        bool Collides = true;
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

    // The material over most of the brush, for a shape that has none of its faces.
    class MostCommonMaterial
    {
    public:
        void Add(const BrushMesh& mesh, const BrushFace& face)
        {
            Vec3d doubled = Vec3d::Zero();
            for (std::size_t i = 2; i < face.Loop.size(); ++i)
            {
                const Vec3d& first = mesh.Vertices[face.Loop[0]].Position;
                doubled += (mesh.Vertices[face.Loop[i - 1]].Position - first)
                               .Cross(mesh.Vertices[face.Loop[i]].Position - first);
            }
            auto found = std::ranges::find_if(Areas, [&](const auto& held) { return SameFaceMaterial(held.first, face.Material); });
            if (found == Areas.end())
                found = Areas.insert(found, { face.Material, 0.0f });
            found->second += doubled.Magnitude();
        }

        void PutOn(BrushMesh& mesh) const
        {
            const auto most = std::ranges::max_element(Areas, {}, &std::pair<FaceMaterial, float>::second);
            for (BrushFace& face : mesh.Faces)
                face.Material.Material = most->first.Material;
        }

    private:
        std::vector<std::pair<FaceMaterial, float>> Areas;
    };

    // What a brush with Box or Hull collides as, in its own frame: the box of its
    // vertices, or their convex hull. nullopt when it has no such shape.
    std::optional<BrushMesh> SimplifiedCollision(BrushCollision shape, const BrushEvaluated& evaluated)
    {
        Aabb3d bounds = Aabb3d::Empty();
        std::vector<Vec3d> points;
        MostCommonMaterial material;
        for (const BrushPiece& piece : evaluated.Pieces)
        {
            if (!Admits(BrushRoleFilter::Solids, evaluated.Meshes[piece.MeshIndex].Role))
                continue;
            const BrushMesh& mesh = *piece.Mesh;
            if (!BrushIsClosed(mesh) || BrushWindsInward(mesh))
                return std::nullopt;
            for (const BrushFace& face : mesh.Faces)
            {
                material.Add(mesh, face);
                for (const std::uint32_t v : face.Loop)
                {
                    points.push_back(piece.Placement.TransformPoint(mesh.Vertices[v].Position));
                    bounds.ExpandToInclude(points.back());
                }
            }
        }
        if (points.empty())
            return std::nullopt;
        BrushMesh simplified;
        if (shape == BrushCollision::Box)
        {
            BrushOps::AppendRebased(simplified, Transform3f::Identity(),
                                    BrushOps::MakeBox((bounds.Max - bounds.Min) * 0.5f),
                                    Transform3f::Translation(bounds.Center()));
            material.PutOn(simplified);
            return simplified;
        }

        for (const Vec3d& corner : ConvexHullTriangles(points))
        {
            const auto index = static_cast<std::uint32_t>(simplified.Vertices.size());
            simplified.Vertices.push_back(BrushVertex{ corner });
            if (index % 3 == 0)
                simplified.Faces.emplace_back();
            simplified.Faces.back().Loop.push_back(index);
        }
        if (!BrushValidateAndRepair(simplified).Closed)
            return std::nullopt;
        material.PutOn(simplified);
        return simplified;
    }

    using MaterialSight = std::function<FaceSight(const AssetRef&)>;

    // `sight` asked once per material; without one, nothing hides anything.
    MaterialSight Remembering(const MaterialSight& sight)
    {
        if (!sight)
            return [](const AssetRef&) { return FaceSight{}; };
        return [sight, seen = std::unordered_map<std::string, FaceSight>{}](const AssetRef& material) mutable {
            // Keyed as SameAsset compares: by id where there is one.
            const auto [at, added] =
                seen.try_emplace(material.Id.IsValid() ? AssetIdToString(material.Id) : material.Path);
            if (added)
                at->second = sight(material);
            return at->second;
        };
    }

    // What blocks a body hides what lies against it, however it looks.
    constexpr FaceSight kSolidSight{ .Opaque = true, .DoubleSided = false };

    // Whether what is drawn of `pieces` is also what collides, and cleans the same.
    bool DrawnIsWhatCollides(std::span<const CookPiece> pieces, bool hidesFaces, const MaterialSight& sight,
                             const AssetRef& levelDefault)
    {
        const auto looksSolid = [&](const BrushFace& face) {
            return sight(EffectiveMaterial(face.Material, levelDefault)) == kSolidSight;
        };
        return std::ranges::all_of(pieces, [&](const CookPiece& piece) {
            return piece.Drawn && piece.Collides
                && (!hidesFaces || std::ranges::all_of(piece.Mesh->Faces, looksSolid));
        });
    }

    // The piece `entity` collides as where it asks for a Box or Hull; nullopt
    // where it has no such shape. Its mesh is kept in `meshes`.
    std::optional<CookPiece> SimplifiedPiece(EntityId entity, BrushCollision shape, const BrushEvaluated& evaluated,
                                             const Transform3f& entityWorld, bool cleans,
                                             std::deque<BrushMesh>& meshes)
    {
        std::optional<BrushMesh> mesh = SimplifiedCollision(shape, evaluated);
        if (!mesh.has_value())
            return std::nullopt;
        return CookPiece{ entity, &meshes.emplace_back(std::move(*mesh)), entityWorld,
                          cleans ? std::optional(kSimplifiedCollisionGroup) : std::nullopt, false, true };
    }

    // One stream: `pieces` cleaned among themselves by their groups when
    // `cleanup` asks, then tessellated in their order. Only the drawn stream
    // reports what the cleanup found about what is seen; the collision stream
    // reports a brush it could not clean only when the drawn stream lacks it.
    std::vector<CookBrushGeometry> CookStream(std::span<const CookPiece* const> pieces, bool drawnStream,
                                              const AssetRef& levelDefault, CookChartSet* charts,
                                              float chartConeDegrees, float luxelSize, std::uint64_t maxCutTriangles,
                                              const CookBrushCleanupInput* cleanup, const MaterialSight& sight,
                                              const NoteSink& note)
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
    std::deque<BrushMesh> simplified; // what pieces colliding as a Box or Hull point at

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
        const std::optional<CleanupMembership> membership =
            MembershipOf(settings, document, entity, note);
        bool collidesAsDrawn = settings.Collision == BrushCollision::AsDrawn;
        if (settings.Collision == BrushCollision::Box || settings.Collision == BrushCollision::Hull)
        {
            if (const std::optional<CookPiece> shape = SimplifiedPiece(
                    entity, settings.Collision, *evaluated, *transform, membership.has_value(), simplified))
                pieces.push_back(*shape);
            else
            {
                note({ CookBrushNote::Kind::ShapeAsDrawn, entity, {} });
                collidesAsDrawn = true;
            }
        }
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
    const auto cook = [&](std::span<const CookPiece* const> stream, bool drawnStream, CookChartSet* streamCharts,
                          const MaterialSight& sight) {
        return CookStream(stream, drawnStream, levelDefault, streamCharts, chartConeDegrees, luxelSize,
                          policy.MaxCutTriangles, cleanup, sight, note);
    };
    const bool hides = cleanup != nullptr && cleanup->Steps.RemoveHiddenFaces;
    const MaterialSight drawnSight = Remembering(hides ? cleanup->Sight : nullptr);
    CookBrushStreams streams;
    streams.Render = cook(where([](const CookPiece& piece) { return piece.Drawn; }), true, charts, drawnSight);
    if (DrawnIsWhatCollides(pieces, hides, drawnSight, levelDefault))
        return streams;
    streams.Collision = cook(where([](const CookPiece& piece) { return piece.Collides; }), false, nullptr,
                             [](const AssetRef&) { return kSolidSight; });
    return streams;
}
