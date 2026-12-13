#include "BrushCleanup.h"

#include "BrushBounds.h"
#include "BrushOps.h"
#include "BrushValidation.h"
#include "CarveSurround.h"
#include "FaceMaterial.h"
#include "PlanarRegion.h"
#include "PointGrid.h"
#include "SolidBoolean.h"
#include "SolidFaces.h"

#include <math/geometry/3d/Plane.h>
#include <math/geometry/Segment.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <numeric>
#include <ranges>
#include <unordered_map>
#include <utility>

namespace
{
    // The share of its area a face may lose to rounding and still survive whole.
    constexpr double kWholeFace = 1e-9;
    // How close to another face's edge a vertex a rebuilt face made must lie to
    // be inserted into it, as the Subtract kernel inserts its minted vertices.
    constexpr float kOnEdge = 1e-5f;
    // How far from parallel two faces' normals may be and still lie in one plane.
    constexpr double kParallel = 1e-6;
    // How far from a face's plane another face's vertices may lie and still be
    // in it: the brush weld tolerance.
    constexpr float kInPlane = 1e-4f;
    constexpr std::uint32_t kNone = 0xFFFFFFFFu;

    // Union-find over piece indices; a set's root is its lowest member.
    class Islands
    {
    public:
        explicit Islands(std::size_t count) : Parent(count) { std::iota(Parent.begin(), Parent.end(), 0u); }

        std::uint32_t Find(std::uint32_t i)
        {
            while (Parent[i] != i)
                i = Parent[i] = Parent[Parent[i]];
            return i;
        }
        void Join(std::uint32_t a, std::uint32_t b)
        {
            a = Find(a);
            b = Find(b);
            if (a != b)
                Parent[std::max(a, b)] = std::min(a, b);
        }

    private:
        std::vector<std::uint32_t> Parent;
    };

    Aabb3d Padded(const Aabb3d& bounds, float pad)
    {
        const Vec3d p{ pad, pad, pad };
        return Aabb3d::FromMinMax(bounds.Min - p, bounds.Max + p);
    }

    std::vector<Vec3dd> PositionsOf(const BrushMesh& mesh)
    {
        std::vector<Vec3dd> positions;
        positions.reserve(mesh.Vertices.size());
        for (const BrushVertex& v : mesh.Vertices)
            positions.push_back(v.Position.As<double>());
        return positions;
    }

    Vec3dd UnitNormal(const BrushMesh& mesh, const BrushFace& face)
    {
        return BrushFaceNewellVector(mesh, face).Normalized();
    }

    // Whether every vertex of `other` lies in `face`'s plane, the two facing
    // the same way.
    bool InOnePlane(const BrushMesh& mesh, const BrushFace& face, const BrushMesh& otherMesh, const BrushFace& other)
    {
        const Vec3dd normal = UnitNormal(mesh, face);
        if (normal.Dot(UnitNormal(otherMesh, other)) < 1.0 - kParallel)
            return false;
        const Vec3dd origin = mesh.Vertices[face.Loop.front()].Position.As<double>();
        return std::ranges::all_of(other.Loop, [&](std::uint32_t v) {
            return std::abs(normal.Dot(otherMesh.Vertices[v].Position.As<double>() - origin)) <= kInPlane;
        });
    }

    // Whether two faces in one plane, facing the same way, share area.
    bool ShareArea(const BrushMesh& mesh, const BrushFace& face, const BrushMesh& otherMesh, const BrushFace& other)
    {
        const PlaneFrame frame(UnitNormal(mesh, face).As<float>());
        std::vector<Vec2d> a, b;
        for (std::uint32_t v : face.Loop)
            a.push_back(frame.To(mesh.Vertices[v].Position));
        for (std::uint32_t v : other.Loop)
            b.push_back(frame.To(otherMesh.Vertices[v].Position));
        return PolygonsOverlap2D(a, b, kInPlane);
    }

    bool DrawnOverEachOther(const BrushMesh& a, const BrushMesh& b)
    {
        for (const BrushFace& face : a.Faces)
            for (const BrushFace& other : b.Faces)
                if (!SameFaceMaterial(face.Material, other.Material) && InOnePlane(a, face, b, other)
                    && ShareArea(a, face, b, other))
                    return true;
        return false;
    }

    enum class Survival : std::uint8_t
    {
        Whole,  // every face survived whole: the piece is as it was
        Cut,    // the piece lost surface and was rebuilt
        Failed, // a surviving region could not be rebuilt as faces
    };

    // Hands `mesh`, input `input` of a union, the faces of it that survive.
    Survival KeepSurvivors(BrushMesh& mesh, const SolidTriangles& boundary, std::uint32_t input)
    {
        const std::vector<SolidFaceGroup> groups =
            GroupSolidFaces(boundary, [&](std::uint32_t t) { return boundary.Input[t] == input; });
        std::vector<const SolidFaceGroup*> groupOf(mesh.Faces.size(), nullptr);
        for (const SolidFaceGroup& group : groups)
            if (group.Face < mesh.Faces.size())
                groupOf[group.Face] = &group;

        std::vector<std::uint8_t> whole(mesh.Faces.size(), 0);
        bool allWhole = true;
        for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
        {
            if (groupOf[f] != nullptr)
            {
                double kept = 0.0;
                for (std::uint32_t t : groupOf[f]->Triangles)
                    kept += SolidTriangleArea(boundary, t);
                const double area = BrushFaceNewellVector(mesh, mesh.Faces[f]).Magnitude() * 0.5;
                whole[f] = kept >= area * (1.0 - kWholeFace) ? 1 : 0;
            }
            allWhole = allWhole && whole[f] != 0;
        }
        if (allWhole)
            return Survival::Whole;

        // Faces that survive whole keep their loops, so the original vertices
        // stay at their indices; a rebuilt face names an original vertex where
        // a boundary point has its bits.
        BrushMesh out;
        out.Vertices = mesh.Vertices;
        out.SoftEdges = mesh.SoftEdges;
        std::vector<std::uint32_t> faceSource;
        for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
            if (whole[f] != 0)
            {
                out.Faces.push_back(mesh.Faces[f]);
                faceSource.push_back(f);
            }
        const auto base = static_cast<std::uint32_t>(mesh.Vertices.size());
        PointPool<Vec3d> minted(kSolidFaceWeld);
        SolidFaceVertices vertices(boundary, minted, mesh, out);
        for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
        {
            if (groupOf[f] == nullptr || whole[f] != 0)
                continue;
            const std::optional<SolidFaceRegion> region = SolidFaceRegionOf(boundary, groupOf[f]->Triangles, minted);
            if (!region.has_value())
                return Survival::Failed;
            for (const std::vector<std::uint32_t>& piece : region->Pieces)
            {
                BrushFace face;
                face.Material = mesh.Faces[f].Material;
                for (const std::uint32_t point : piece)
                {
                    const std::uint32_t v = vertices.Vertex(point);
                    const std::uint32_t source = vertices.SourceOf()[v - base];
                    face.Loop.push_back(source != kBrushNoElement ? source : v);
                }
                out.Faces.push_back(std::move(face));
                faceSource.push_back(f);
            }
        }
        if (out.Faces.empty())
        {
            mesh = {};
            return Survival::Cut;
        }

        // A vertex the union made on an edge a whole face keeps is inserted
        // there, so the piece meets itself without a T-junction.
        for (std::uint32_t v = base; v < out.Vertices.size(); ++v)
            if (vertices.SourceOf()[v - base] == kBrushNoElement)
                InsertOnCollinearEdges(out, v, kOnEdge);
        CarrySoftEdges(mesh, out, faceSource, kOnEdge);
        if (!BrushValidateAndRepair(out, 0.0f).Ok)
            return Survival::Failed;
        mesh = std::move(out);
        return Survival::Cut;
    }

    bool SameBits(const Vec3d& a, const Vec3d& b)
    {
        return std::bit_cast<std::uint32_t>(a.X) == std::bit_cast<std::uint32_t>(b.X)
            && std::bit_cast<std::uint32_t>(a.Y) == std::bit_cast<std::uint32_t>(b.Y)
            && std::bit_cast<std::uint32_t>(a.Z) == std::bit_cast<std::uint32_t>(b.Z);
    }

}

HiddenFacesResult RemoveHiddenFaces(std::span<BrushMesh> pieces, std::span<const std::uint8_t> opaque,
                                    std::uint64_t maxTriangles)
{
    HiddenFacesResult result;
    result.Changed.assign(pieces.size(), 0);

    // A room is no occluder: its solid is everything outside it, so two rooms
    // lying flush would hide each other entirely.
    std::vector<std::vector<Vec3dd>> positions(pieces.size());
    std::vector<Aabb3d> bounds(pieces.size(), Aabb3d::Empty());
    std::vector<std::uint32_t> occluders;
    for (std::uint32_t p = 0; p < pieces.size(); ++p)
    {
        if (p >= opaque.size() || opaque[p] == 0 || pieces[p].Faces.empty() || !BrushIsClosed(pieces[p]))
            continue;
        positions[p] = PositionsOf(pieces[p]);
        if (BrushSignedVolume(pieces[p], positions[p]) <= 0.0)
            continue;
        bounds[p] = Padded(BrushWorldBounds(pieces[p], Transform3f::Identity()), kInPlane);
        occluders.push_back(p);
    }

    // Islands of touching bounds, swept along x so only neighbours are compared.
    std::vector<std::uint32_t> byX = occluders;
    std::ranges::sort(byX, [&](std::uint32_t a, std::uint32_t b) {
        return bounds[a].Min.X != bounds[b].Min.X ? bounds[a].Min.X < bounds[b].Min.X : a < b;
    });
    Islands islands(pieces.size());
    std::vector<std::pair<std::uint32_t, std::uint32_t>> touching;
    for (std::size_t i = 0; i < byX.size(); ++i)
        for (std::size_t j = i + 1; j < byX.size() && bounds[byX[j]].Min.X <= bounds[byX[i]].Max.X; ++j)
            if (bounds[byX[i]].Intersects(bounds[byX[j]]))
            {
                islands.Join(byX[i], byX[j]);
                touching.emplace_back(std::min(byX[i], byX[j]), std::max(byX[i], byX[j]));
            }

    std::ranges::sort(touching);
    for (const auto& [a, b] : touching)
        if (DrawnOverEachOther(pieces[a], pieces[b]))
            result.Conflicts.push_back(HiddenFaceConflict{ a, b });

    std::map<std::uint32_t, std::vector<std::uint32_t>> members;
    for (const std::uint32_t p : occluders)
        members[islands.Find(p)].push_back(p);
    for (auto& [root, united] : members)
    {
        while (united.size() >= 2)
        {
            std::vector<SolidInput> inputs;
            inputs.reserve(united.size());
            for (const std::uint32_t p : united)
                inputs.push_back(SolidInput{ &pieces[p], positions[p], false });
            const SolidBooleanResult solved = CombineSolids(inputs, {}, maxTriangles);
            if ((solved.Status == SolidBooleanStatus::NotClosed || solved.Status == SolidBooleanStatus::NoVolume)
                && solved.FailedInput < united.size())
            {
                // Not a solid the solver can read: it hides nothing, and the
                // rest of the island is united without it.
                result.Unsolved.push_back(united[solved.FailedInput]);
                united.erase(united.begin() + solved.FailedInput);
                continue;
            }
            if (solved.Status != SolidBooleanStatus::Ok)
            {
                result.Unsolved.insert(result.Unsolved.end(), united.begin(), united.end());
                break;
            }
            for (std::uint32_t i = 0; i < united.size(); ++i)
            {
                BrushMesh kept = pieces[united[i]];
                switch (KeepSurvivors(kept, solved.Boundary, i))
                {
                case Survival::Whole: break;
                case Survival::Cut:
                    pieces[united[i]] = std::move(kept);
                    result.Changed[united[i]] = 1;
                    break;
                case Survival::Failed: result.Unsolved.push_back(united[i]); break;
                }
            }
            break;
        }
    }
    std::ranges::sort(result.Unsolved);
    return result;
}

bool MergeRedundantFaces(BrushMesh& mesh)
{
    bool changed = false;
    for (bool merged = true; merged;)
    {
        merged = false;
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>> edgeFaces;
        for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
        {
            const std::vector<std::uint32_t>& loop = mesh.Faces[f].Loop;
            for (std::size_t i = 0; i < loop.size(); ++i)
            {
                const std::uint32_t a = loop[i], b = loop[(i + 1) % loop.size()];
                edgeFaces[{ std::min(a, b), std::max(a, b) }].push_back(f);
            }
        }
        for (std::uint32_t f = 0; f < mesh.Faces.size() && !merged; ++f)
        {
            const std::vector<std::uint32_t> loop = mesh.Faces[f].Loop;
            for (std::size_t i = 0; i < loop.size() && !merged; ++i)
            {
                const std::uint32_t a = loop[i], b = loop[(i + 1) % loop.size()];
                const std::vector<std::uint32_t>& users = edgeFaces[{ std::min(a, b), std::max(a, b) }];
                if (users.size() != 2)
                    continue;
                const std::uint32_t g = users[0] == f ? users[1] : users[0];
                if (g <= f || !FacesDrawAlike(mesh.Faces[f].Material, mesh.Faces[g].Material)
                    || !InOnePlane(mesh, mesh.Faces[f], mesh, mesh.Faces[g]))
                    continue;
                BrushMesh next = BrushOps::DissolveEdge(mesh, a, b);
                if (next.Faces.size() >= mesh.Faces.size())
                    continue; // refused: the two share more than this edge
                mesh = std::move(next);
                merged = changed = true;
            }
        }
    }
    return changed;
}

std::vector<std::uint8_t> ResolveTJunctions(std::span<BrushMesh> pieces, float tolerance)
{
    std::vector<std::uint8_t> changed(pieces.size(), 0);
    const float reach = tolerance * tolerance;

    // Every vertex either takes the bits of the first canonical vertex of
    // another piece within tolerance, or becomes canonical itself.
    struct Canonical
    {
        Vec3d         Position;
        std::uint32_t Piece = 0;
        std::uint32_t Vertex = 0;
    };
    std::vector<Canonical> canon;
    PointGrid grid(kTJunctionCell);
    // Per piece: canonical -> its vertex that took that canonical's bits.
    std::vector<std::unordered_map<std::uint32_t, std::uint32_t>> took(pieces.size());
    for (std::uint32_t p = 0; p < pieces.size(); ++p)
    {
        BrushMesh& mesh = pieces[p];
        // Only vertices a face uses are points of the surface: one a merge or
        // the union left behind must not split the edges it was removed from.
        std::vector<std::uint8_t> used(mesh.Vertices.size(), 0);
        for (const BrushFace& face : mesh.Faces)
            for (const std::uint32_t v : face.Loop)
                used[v] = 1;
        for (std::uint32_t v = 0; v < mesh.Vertices.size(); ++v)
        {
            if (used[v] == 0)
                continue;
            Vec3d& position = mesh.Vertices[v].Position;
            std::uint32_t best = kNone;
            grid.ForNear(position, tolerance, [&](std::uint32_t c) {
                if (c < best && canon[c].Piece != p && Vec3d::SqrDistance(canon[c].Position, position) <= reach)
                    best = c;
            });
            // Two of one piece's vertices never take one position: that would
            // collapse an edge of it.
            if (best != kNone && took[p].emplace(best, v).second)
            {
                if (!SameBits(position, canon[best].Position))
                {
                    position = canon[best].Position;
                    changed[p] = 1;
                }
                continue;
            }
            grid.Add(static_cast<std::uint32_t>(canon.size()), position);
            canon.push_back(Canonical{ position, p, v });
        }
    }

    // Every canonical vertex lying on an edge, away from its ends, splits it.
    std::vector<std::uint32_t> visited(canon.size(), kNone);
    std::uint32_t stamp = 0;
    for (std::uint32_t p = 0; p < pieces.size(); ++p)
    {
        BrushMesh& mesh = pieces[p];
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>> splits; // lo -> hi
        for (const BrushFace& face : mesh.Faces)
            for (std::size_t i = 0; i < face.Loop.size(); ++i)
            {
                const std::uint32_t a = face.Loop[i], b = face.Loop[(i + 1) % face.Loop.size()];
                splits.emplace(std::pair{ std::min(a, b), std::max(a, b) }, std::vector<std::uint32_t>{});
            }

        std::unordered_map<std::uint32_t, std::uint32_t> added; // canonical -> vertex made for it
        for (auto& [edge, run] : splits)
        {
            const Vec3d a = mesh.Vertices[edge.first].Position;
            const Vec3d b = mesh.Vertices[edge.second].Position;
            const float length = Vec3d::Distance(a, b);
            if (length <= tolerance)
                continue;
            ++stamp;
            std::vector<std::pair<float, std::uint32_t>> hits;
            grid.ForAlong(a, b, tolerance, [&](std::uint32_t c) {
                if (visited[c] == stamp)
                    return;
                visited[c] = stamp;
                const Vec3d& q = canon[c].Position;
                if (SqrDistanceToSegment(q, a, b) > reach)
                    return;
                const float t = SegmentClosestT(q, a, b);
                if (t * length <= tolerance || (1.0f - t) * length <= tolerance)
                    return;
                hits.emplace_back(t, c);
            });
            std::ranges::sort(hits);
            float last = -1.0f;
            for (const auto& [t, c] : hits)
            {
                if (last >= 0.0f && (t - last) * length <= tolerance)
                    continue;
                last = t;
                std::uint32_t vertex = kNone;
                if (canon[c].Piece == p)
                    vertex = canon[c].Vertex;
                else if (const auto own = took[p].find(c); own != took[p].end())
                    vertex = own->second;
                else if (const auto made = added.find(c); made != added.end())
                    vertex = made->second;
                else
                {
                    vertex = static_cast<std::uint32_t>(mesh.Vertices.size());
                    mesh.Vertices.push_back(BrushVertex{ canon[c].Position });
                    added.emplace(c, vertex);
                }
                if (vertex != edge.first && vertex != edge.second)
                    run.push_back(vertex);
            }
        }
        std::erase_if(splits, [](const auto& split) { return split.second.empty(); });
        if (splits.empty())
            continue;
        changed[p] = 1;

        for (BrushFace& face : mesh.Faces)
        {
            std::vector<std::uint32_t> loop;
            for (std::size_t i = 0; i < face.Loop.size(); ++i)
            {
                const std::uint32_t from = face.Loop[i], to = face.Loop[(i + 1) % face.Loop.size()];
                loop.push_back(from);
                const auto split = splits.find({ std::min(from, to), std::max(from, to) });
                if (split == splits.end())
                    continue;
                const auto insert = [&](std::uint32_t v) {
                    // A vertex the face already has would fold its loop.
                    if (std::ranges::find(face.Loop, v) == face.Loop.end())
                        loop.push_back(v);
                };
                if (from < to)
                    std::ranges::for_each(split->second, insert);
                else
                    std::ranges::for_each(split->second | std::views::reverse, insert);
            }
            face.Loop = std::move(loop);
        }

        // A soft edge stays soft along every part it was split into.
        for (const auto& [edge, run] : splits)
            if (BrushEdgeIsSoft(mesh, edge.first, edge.second))
            {
                BrushSetEdgeSoft(mesh, edge.first, edge.second, false);
                std::uint32_t from = edge.first;
                for (const std::uint32_t v : run)
                {
                    BrushSetEdgeSoft(mesh, from, v, true);
                    from = v;
                }
                BrushSetEdgeSoft(mesh, from, edge.second, true);
            }
    }
    return changed;
}
