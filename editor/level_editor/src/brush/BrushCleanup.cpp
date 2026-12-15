#include "BrushCleanup.h"

#include "BrushBounds.h"
#include "BrushEvaluation.h"
#include "BrushOps.h"
#include "BrushSubtract.h"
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
#include <deque>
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

    // Whether `other` lies in the plane through `origin` facing `normal` (unit),
    // facing the same way.
    bool InPlane(const Vec3dd& normal, const Vec3dd& origin, const BrushMesh& otherMesh, const BrushFace& other)
    {
        if (normal.Dot(UnitNormal(otherMesh, other)) < 1.0 - kParallel)
            return false;
        return std::ranges::all_of(other.Loop, [&](std::uint32_t v) {
            return std::abs(normal.Dot(otherMesh.Vertices[v].Position.As<double>() - origin)) <= kInPlane;
        });
    }

    bool InOnePlane(const BrushMesh& mesh, const BrushFace& face, const BrushMesh& otherMesh, const BrushFace& other)
    {
        return InPlane(UnitNormal(mesh, face), mesh.Vertices[face.Loop.front()].Position.As<double>(), otherMesh, other);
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

    bool HasEdge(const BrushFace& face, std::uint32_t a, std::uint32_t b)
    {
        for (std::size_t i = 0; i < face.Loop.size(); ++i)
        {
            const std::uint32_t p = face.Loop[i], q = face.Loop[(i + 1) % face.Loop.size()];
            if ((p == a && q == b) || (p == b && q == a))
                return true;
        }
        return false;
    }

    bool IsSimple(std::vector<std::uint32_t> loop)
    {
        std::ranges::sort(loop);
        return std::ranges::adjacent_find(loop) == loop.end();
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

    double SurfaceArea(const BrushMesh& mesh)
    {
        double area = 0.0;
        for (const BrushFace& face : mesh.Faces)
            area += BrushFaceNewellVector(mesh, face).Magnitude() * 0.5;
        return area;
    }

    // A piece that covers another, and how it is cut from it.
    struct Cover
    {
        std::uint32_t  Piece = 0;
        SubtractCutter Cutter;
    };

    BrushMesh FacesWhere(const BrushMesh& mesh, std::span<const FaceSight> sight, auto keep)
    {
        BrushMesh out = mesh;
        out.Faces.clear();
        for (std::size_t f = 0; f < mesh.Faces.size(); ++f)
            if (keep(sight[f]))
                out.Faces.push_back(mesh.Faces[f]);
        return out;
    }

    // Takes from `mesh`, in world space, what `covers` hide of the front of its
    // faces, cutting `placed`, the mesh it was placed from. A cover the solver
    // cannot read is moved to `unreadable` and hides nothing.
    Survival LoseTo(BrushMesh& mesh, const PlacedBrush& placed, std::vector<Cover> covers, std::uint64_t maxTriangles,
                    std::vector<std::uint32_t>& unreadable)
    {
        // Turned round, so the air before a face is the side a cutter takes from.
        const BrushMesh turned = BrushOps::FlipAllFaces(*placed.Mesh);
        BrushSubtractResult cut;
        for (;;)
        {
            if (covers.empty())
                return Survival::Whole;
            std::vector<SubtractCutter> cutters;
            for (const Cover& cover : covers)
                cutters.push_back(cover.Cutter);
            cut = SubtractFromBrush(turned, placed.ToWorld, cutters, maxTriangles);
            const bool unread =
                cut.Status == SolidBooleanStatus::NotClosed || cut.Status == SolidBooleanStatus::NoVolume;
            if (!unread || cut.FailedInput == 0)
                break;
            unreadable.push_back(covers[cut.FailedInput - 1].Piece);
            covers.erase(covers.begin() + (cut.FailedInput - 1));
        }
        if (cut.Status != SolidBooleanStatus::Ok)
            return Survival::Failed;
        if (std::ranges::none_of(cut.Removes, [](std::uint8_t removes) { return removes != 0; }))
            return Survival::Whole;
        std::vector<BrushFace> own; // without the faces the cutters made
        for (std::size_t f = 0; f < cut.Mesh.Faces.size(); ++f)
            if (const std::uint32_t source = cut.ToSource.FaceTable[f]; source != kBrushNoElement)
            {
                own.push_back(std::move(cut.Mesh.Faces[f]));
                own.back().Material = mesh.Faces[source].Material;
            }
        cut.Mesh.Faces = std::move(own);
        if (SurfaceArea(cut.Mesh) >= SurfaceArea(turned) * (1.0 - kWholeFace))
            return Survival::Whole;
        const BrushMesh local = BrushOps::FlipAllFaces(cut.Mesh);
        BrushMesh kept;
        BrushOps::AppendRebased(kept, Transform3f::Identity(), local, placed.ToWorld);
        // The world mesh's own materials and projections, to the bit.
        for (std::size_t f = 0; f < kept.Faces.size(); ++f)
            kept.Faces[f].Material = local.Faces[f].Material;
        if (kept.Faces.empty())
            kept = {};
        else if (!BrushValidateAndRepair(kept, 0.0f).Ok)
            return Survival::Failed;
        mesh = std::move(kept);
        return Survival::Cut;
    }

}

HiddenFacesResult RemoveHiddenFaces(std::span<BrushMesh> pieces, std::span<const HiddenFacePiece> facts,
                                    std::uint64_t maxTriangles)
{
    HiddenFacesResult result;
    result.Changed.assign(pieces.size(), 0);

    std::vector<std::vector<Vec3dd>> positions(pieces.size());
    std::vector<Aabb3d> bounds(pieces.size(), Aabb3d::Empty());
    std::vector<std::uint32_t> occluders, surfaces;
    for (std::uint32_t p = 0; p < pieces.size(); ++p)
    {
        if (pieces[p].Faces.empty())
            continue;
        bounds[p] = PaddedBounds(BrushWorldBounds(pieces[p], Transform3f::Identity()), kInPlane);
        positions[p] = PositionsOf(pieces[p]);
        if (!BrushIsClosed(pieces[p]) || BrushSignedVolume(pieces[p], positions[p]) <= 0.0)
            surfaces.push_back(p);
        else if (std::ranges::all_of(facts[p].Sight, &FaceSight::Opaque))
            occluders.push_back(p);
    }
    const auto sameGroup = [&](std::uint32_t a, std::uint32_t b) {
        return facts[a].Cleanup.Group == facts[b].Cleanup.Group;
    };

    // Islands of touching bounds within one group, swept along x so only
    // neighbours are compared.
    std::vector<std::uint32_t> byX = occluders;
    std::ranges::sort(byX, [&](std::uint32_t a, std::uint32_t b) {
        return bounds[a].Min.X != bounds[b].Min.X ? bounds[a].Min.X < bounds[b].Min.X : a < b;
    });
    Islands islands(pieces.size());
    std::vector<std::pair<std::uint32_t, std::uint32_t>> touching;
    for (std::size_t i = 0; i < byX.size(); ++i)
        for (std::size_t j = i + 1; j < byX.size() && bounds[byX[j]].Min.X <= bounds[byX[i]].Max.X; ++j)
            if (sameGroup(byX[i], byX[j]) && bounds[byX[i]].Intersects(bounds[byX[j]]))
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

    // `among` that `p` cleans against, and that `admits` lets through.
    const auto touchingCovers = [&](std::uint32_t p, std::span<const Cover> among, std::vector<Cover>& out,
                                    auto admits) {
        for (const Cover& cover : among)
            if (CleansAgainst(facts[p].Cleanup, facts[cover.Piece].Cleanup) && admits(cover.Piece)
                && bounds[p].Intersects(bounds[cover.Piece]))
                out.push_back(cover);
    };
    const auto any = [](std::uint32_t) { return true; };

    // Every cover is a piece as it was placed, so the order pieces lose in
    // changes nothing.
    std::vector<Cover> filled;
    for (const std::uint32_t p : occluders)
        filled.push_back(Cover{ p, { facts[p].Placed.Mesh, facts[p].Placed.ToWorld } });
    std::deque<BrushMesh> backs; // each surface's opaque faces as what lies behind them
    std::vector<Cover> walls;
    for (const std::uint32_t r : surfaces)
    {
        BrushMesh opaque =
            FacesWhere(*facts[r].Placed.Mesh, facts[r].Sight, [](const FaceSight& sight) { return sight.Opaque; });
        if (opaque.Faces.empty())
            continue;
        backs.push_back(BrushOps::FlipAllFaces(opaque));
        walls.push_back(Cover{ r, { &backs.back(), facts[r].Placed.ToWorld, /*Flush*/ true } });
    }

    for (const std::uint32_t r : surfaces)
    {
        std::vector<Cover> covers;
        touchingCovers(r, filled, covers, any);
        if (covers.empty())
            continue;
        const auto oneSided = [](const FaceSight& sight) { return !sight.DoubleSided; };
        const auto doubleSided = [](const FaceSight& sight) { return sight.DoubleSided; };
        const BrushMesh cuttable = FacesWhere(*facts[r].Placed.Mesh, facts[r].Sight, oneSided);
        if (cuttable.Faces.empty())
            continue;
        BrushMesh kept = FacesWhere(pieces[r], facts[r].Sight, oneSided);
        const Survival survival =
            LoseTo(kept, { &cuttable, facts[r].Placed.ToWorld }, std::move(covers), maxTriangles, result.Unsolved);
        if (survival == Survival::Failed)
            result.Unsolved.push_back(r);
        if (survival != Survival::Cut)
            continue;
        if (cuttable.Faces.size() < facts[r].Sight.size())
            BrushOps::AppendRebased(kept, Transform3f::Identity(), FacesWhere(pieces[r], facts[r].Sight, doubleSided),
                                    Transform3f::Identity());
        if (kept.Faces.empty())
        {
            result.Buried.push_back(r);
            continue;
        }
        pieces[r] = std::move(kept);
        result.Changed[r] = 1;
    }

    // A solid already united with its own group's solids loses to the other
    // groups' it cleans against as they were placed, and to every opaque
    // surface face pressed against it.
    const auto loseFlush = [&](std::uint32_t p) {
        std::vector<Cover> covers;
        touchingCovers(p, filled, covers, [&](std::uint32_t other) { return !sameGroup(p, other); });
        touchingCovers(p, walls, covers, any);
        if (covers.empty() || pieces[p].Faces.empty())
            return;
        // What the union left of it exists only in world space.
        const BrushMesh united = result.Changed[p] != 0 ? pieces[p] : BrushMesh{};
        const PlacedBrush placed =
            result.Changed[p] != 0 ? PlacedBrush{ &united, Transform3f::Identity() } : facts[p].Placed;
        switch (LoseTo(pieces[p], placed, std::move(covers), maxTriangles, result.Unsolved))
        {
        case Survival::Whole: break;
        case Survival::Cut: result.Changed[p] = 1; break;
        case Survival::Failed: result.Unsolved.push_back(p); break;
        }
    };
    for (const std::uint32_t p : occluders)
        loseFlush(p);
    std::ranges::sort(result.Unsolved);
    const auto repeats = std::ranges::unique(result.Unsolved);
    result.Unsolved.erase(repeats.begin(), repeats.end());
    return result;
}

bool MergeRedundantFaces(BrushMesh& mesh)
{
    const auto count = static_cast<std::uint32_t>(mesh.Vertices.size());
    // The faces using each vertex, a merged face standing for those it took in.
    // A vertex inside a merged face is in no loop but stays listed.
    std::vector<std::vector<std::uint32_t>> usersOf(count);
    for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
        for (const std::uint32_t v : mesh.Faces[f].Loop)
            if (usersOf[v].empty() || usersOf[v].back() != f)
                usersOf[v].push_back(f);

    // The outline of the face whose turn it is, as a ring linked through its
    // vertices, so taking a neighbour in costs the neighbour's size alone.
    std::vector<std::uint32_t> next(count, kNone);
    std::vector<std::uint8_t> onSeam(count, 0);

    // The one other face on edge a -> b of `f`; kNone at a border, or where
    // more than two faces meet.
    const auto across = [&](std::uint32_t f, std::uint32_t a, std::uint32_t b) {
        std::uint32_t other = kNone;
        for (const std::uint32_t g : usersOf[a])
        {
            if (g == f || !HasEdge(mesh.Faces[g], a, b))
                continue;
            if (other != kNone)
                return kNone;
            other = g;
        }
        return other;
    };
    // Takes `g` into the linked outline, across the single run of edges the two
    // share; its corners new to the outline go to `grown`. False when what they
    // share is not one run: the two as one would close a ring around a hole, or
    // pinch at a point.
    const auto takeIn = [&](const std::vector<std::uint32_t>& g, std::vector<std::uint32_t>& grown) {
        const std::size_t n = g.size();
        const auto shared = [&](std::size_t i) { return next[g[(i + 1) % n]] == g[i % n]; };
        std::size_t corners = 0, edges = 0, first = n;
        for (std::size_t i = 0; i < n; ++i)
        {
            corners += next[g[i]] != kNone ? 1u : 0u;
            edges += shared(i) ? 1u : 0u;
            if (shared(i) && !shared(i + n - 1))
                first = i;
        }
        if (edges == 0 || first == n || corners != edges + 1)
            return false;
        for (std::size_t i = 0; i <= edges; ++i)
            onSeam[g[(first + i) % n]] = 1;
        for (std::size_t i = 1; i < edges; ++i)
            next[g[(first + i) % n]] = kNone;
        for (std::size_t i = edges; i < n; ++i)
        {
            next[g[(first + i) % n]] = g[(first + i + 1) % n];
            grown.push_back(g[(first + i) % n]);
        }
        return true;
    };

    // Each face in turn takes in what it can, edge by edge outwards. One refused
    // for its shape can fit once the outline has grown around it, or once it has
    // grown itself: the refused are asked again, and the faces go round, until
    // nothing merges.
    bool changed = false;
    for (bool merged = true; merged;)
    {
        merged = false;
        for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
        {
            BrushFace& face = mesh.Faces[f];
            if (face.Loop.size() < 3 || !IsSimple(face.Loop))
                continue;
            for (std::size_t i = 0; i < face.Loop.size(); ++i)
                next[face.Loop[i]] = face.Loop[(i + 1) % face.Loop.size()];
            const Vec3dd origin = mesh.Vertices[face.Loop.front()].Position.As<double>();
            Vec3dd area = BrushFaceNewellVector(mesh, face); // adds up as faces join
            std::vector<std::uint32_t> every = face.Loop;    // each vertex the outline has had
            std::vector<std::uint32_t> asking = face.Loop, refused;
            bool grew = false;
            for (bool again = true; again;)
            {
                again = false;
                for (std::size_t i = 0; i < asking.size(); ++i)
                {
                    const std::uint32_t a = asking[i], b = next[a];
                    if (b == kNone)
                        continue;
                    const std::uint32_t g = across(f, a, b);
                    if (g == kNone || !FacesDrawAlike(face.Material, mesh.Faces[g].Material)
                        || !InPlane(area.Normalized(), origin, mesh, mesh.Faces[g]) || !IsSimple(mesh.Faces[g].Loop))
                        continue;
                    const Vec3dd added = BrushFaceNewellVector(mesh, mesh.Faces[g]);
                    const std::size_t before = asking.size();
                    if (!takeIn(mesh.Faces[g].Loop, asking))
                    {
                        refused.push_back(a);
                        continue;
                    }
                    every.insert(every.end(), asking.begin() + static_cast<std::ptrdiff_t>(before), asking.end());
                    area += added;
                    for (const std::uint32_t v : mesh.Faces[g].Loop)
                    {
                        std::vector<std::uint32_t>& users = usersOf[v];
                        if (std::ranges::find(users, f) != users.end())
                            std::erase(users, g);
                        else
                            std::ranges::replace(users, g, f);
                    }
                    mesh.Faces[g].Loop.clear();
                    grew = again = true;
                }
                asking = std::exchange(refused, {});
                again = again && !asking.empty();
            }
            if (grew)
            {
                std::vector<std::uint32_t> loop;
                const std::uint32_t start = *std::ranges::find_if(every, [&](std::uint32_t v) { return next[v] != kNone; });
                for (std::uint32_t v = start; loop.empty() || v != start; v = next[v])
                    loop.push_back(v);
                face.Loop = std::move(loop);
                merged = changed = true;
            }
            for (const std::uint32_t v : every)
                next[v] = kNone;
        }
    }
    if (!changed)
        return false;

    // Where a seam ended, the outlines may now run straight through.
    for (std::uint32_t v = 0; v < count; ++v)
        if (onSeam[v] != 0)
            BrushOps::DropStraightVertex(mesh, v, usersOf[v]);
    std::erase_if(mesh.Faces, [](const BrushFace& face) { return face.Loop.empty(); });
    for (BrushFace& face : mesh.Faces)
        face.Normal = BrushComputeFaceNormal(mesh, face);
    return true;
}

std::vector<std::uint8_t> ResolveTJunctions(std::span<BrushMesh> pieces, std::span<const CleanupMembership> groups,
                                            float tolerance)
{
    std::vector<std::uint8_t> changed(pieces.size(), 0);
    const auto groupOf = [&](std::uint32_t p) { return p < groups.size() ? groups[p] : CleanupMembership{}; };
    // Main first, so a piece trimming against it finds every Main vertex canonical.
    std::vector<std::uint32_t> order;
    for (const bool mainTurn : { true, false })
        for (std::uint32_t p = 0; p < pieces.size(); ++p)
            if ((groupOf(p).Group == kMainCleanupGroup) == mainTurn)
                order.push_back(p);
    const float reach = tolerance * tolerance;

    // Every vertex either takes the bits of a canonical vertex of another piece
    // within tolerance, or becomes canonical itself.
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
    const auto offersTo = [&](std::uint32_t c, std::uint32_t p) {
        return canon[c].Piece == p || CleansAgainst(groupOf(p), groupOf(canon[c].Piece));
    };
    struct Match
    {
        float         SqrDistance = 0.0f;
        std::uint32_t Canon = 0;
        std::uint32_t Vertex = 0;
        auto operator<=>(const Match&) const = default;
    };
    std::vector<Match> matches;
    for (const std::uint32_t p : order)
    {
        BrushMesh& mesh = pieces[p];
        // Only vertices a face uses are points of the surface: one a merge or
        // the union left behind must not split the edges it was removed from.
        std::vector<std::uint8_t> used(mesh.Vertices.size(), 0);
        for (const BrushFace& face : mesh.Faces)
            for (const std::uint32_t v : face.Loop)
                used[v] = 1;

        matches.clear();
        for (std::uint32_t v = 0; v < mesh.Vertices.size(); ++v)
            if (used[v] != 0)
                grid.ForNear(mesh.Vertices[v].Position, tolerance, [&](std::uint32_t c) {
                    const float distance = Vec3d::SqrDistance(canon[c].Position, mesh.Vertices[v].Position);
                    if (offersTo(c, p) && distance <= reach)
                        matches.push_back(Match{ distance, c, v });
                });
        // Closest first, so a vertex already at a canonical's position has it
        // before one merely near: two of a piece's vertices never share a
        // position, which would collapse an edge of it.
        std::ranges::sort(matches);
        std::vector<std::uint8_t> matched(mesh.Vertices.size(), 0);
        for (const Match& match : matches)
        {
            if (matched[match.Vertex] != 0 || !took[p].emplace(match.Canon, match.Vertex).second)
                continue;
            matched[match.Vertex] = 1;
            Vec3d& position = mesh.Vertices[match.Vertex].Position;
            if (!SameBits(position, canon[match.Canon].Position))
            {
                position = canon[match.Canon].Position;
                changed[p] = 1;
            }
        }
        for (std::uint32_t v = 0; v < mesh.Vertices.size(); ++v)
            if (used[v] != 0 && matched[v] == 0)
            {
                grid.Add(static_cast<std::uint32_t>(canon.size()), mesh.Vertices[v].Position);
                canon.push_back(Canonical{ mesh.Vertices[v].Position, p, v });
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
                if (visited[c] == stamp || !offersTo(c, p))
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
                    // A vertex the face already has, or took on another of
                    // its edges, would fold its loop.
                    if (std::ranges::find(face.Loop, v) == face.Loop.end()
                        && std::ranges::find(loop, v) == loop.end())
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
