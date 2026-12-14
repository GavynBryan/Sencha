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

    // Takes from `mesh`, in world space, what `cutters` cover of the front of
    // its faces. `placed` is the mesh it was placed from, face for face, and is
    // what is cut: turned round, so the air before its faces is the side a
    // cutter takes from. A face a cutter made is left out.
    Survival LoseTo(BrushMesh& mesh, const PlacedBrush& placed, std::span<const SubtractCutter> cutters,
                    std::uint64_t maxTriangles)
    {
        const BrushMesh turned = BrushOps::FlipAllFaces(*placed.Mesh);
        BrushSubtractResult cut = SubtractFromBrush(turned, placed.ToWorld, cutters, maxTriangles);
        if (cut.Status != SolidBooleanStatus::Ok)
            return Survival::Failed;
        if (std::ranges::none_of(cut.Removes, [](std::uint8_t removes) { return removes != 0; }))
            return Survival::Whole;
        std::vector<BrushFace> own;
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

    // Whether the air holds all of a solid, to the weld tolerance.
    bool StandsInAir(const PlacedBrush& solid, const Aabb3d& bounds, std::span<const PlacedBrush> air,
                     std::span<const Aabb3d> airBounds, std::uint64_t maxTriangles)
    {
        std::vector<SubtractCutter> holding;
        for (std::size_t a = 0; a < air.size(); ++a)
            if (bounds.Intersects(airBounds[a]))
                holding.push_back(SubtractCutter{ air[a].Mesh, air[a].ToWorld });
        if (holding.empty())
            return false;
        const BrushSubtractResult outside = SubtractFromBrush(*solid.Mesh, solid.ToWorld, holding, maxTriangles);
        return outside.Status == SolidBooleanStatus::Ok && outside.Mesh.Faces.empty();
    }

}

HiddenFacesResult RemoveHiddenFaces(std::span<BrushMesh> pieces, std::span<const std::uint8_t> opaque,
                                    std::uint64_t maxTriangles, const RoomsOfPieces& rooms)
{
    HiddenFacesResult result;
    result.Changed.assign(pieces.size(), 0);

    // A room is not united with the solids: its solid is everything outside it,
    // so two rooms lying flush would hide each other entirely.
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
        bounds[p] = PaddedBounds(BrushWorldBounds(pieces[p], Transform3f::Identity()), kInPlane);
        occluders.push_back(p);
    }

    // The occluders standing in a room.
    std::vector<Aabb3d> airBounds;
    for (const PlacedBrush& air : rooms.Air)
        airBounds.push_back(BrushWorldBounds(*air.Mesh, air.ToWorld));
    std::vector<std::uint8_t> standing(pieces.size(), 0);
    std::vector<std::uint32_t> stood;
    for (const std::uint32_t p : occluders)
        if (p < rooms.Pieces.size() && StandsInAir(rooms.Pieces[p], bounds[p], rooms.Air, airBounds, maxTriangles))
        {
            standing[p] = 1;
            stood.push_back(p);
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
                if (standing[byX[i]] == standing[byX[j]])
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

    // Where the solids standing in rooms meet them. Both sides lose to the
    // other as it was placed, so their order changes nothing.
    if (!stood.empty())
    {
        const auto settle = [&](std::uint32_t p, const PlacedBrush& placed, std::span<const SubtractCutter> cutters) {
            switch (LoseTo(pieces[p], placed, cutters, maxTriangles))
            {
            case Survival::Whole: break;
            case Survival::Cut: result.Changed[p] = 1; break;
            case Survival::Failed: result.Unsolved.push_back(p); break;
            }
        };
        // Each opaque room's walls as what lies behind them: turned round.
        std::vector<std::pair<std::uint32_t, BrushMesh>> walls;
        for (std::uint32_t r = 0; r < std::min(pieces.size(), rooms.Pieces.size()); ++r)
        {
            if (r >= rooms.IsRoom.size() || rooms.IsRoom[r] == 0 || pieces[r].Faces.empty())
                continue;
            bounds[r] = BrushWorldBounds(pieces[r], Transform3f::Identity());
            if (r < opaque.size() && opaque[r] != 0)
                walls.emplace_back(r, BrushOps::FlipAllFaces(*rooms.Pieces[r].Mesh));
            std::vector<SubtractCutter> covering;
            for (const std::uint32_t p : stood)
                if (bounds[r].Intersects(bounds[p]))
                    covering.push_back(SubtractCutter{ rooms.Pieces[p].Mesh, rooms.Pieces[p].ToWorld });
            if (!covering.empty())
                settle(r, rooms.Pieces[r], covering);
        }
        for (const std::uint32_t p : stood)
        {
            std::vector<SubtractCutter> against;
            for (const auto& [r, behind] : walls)
                if (bounds[r].Intersects(bounds[p]))
                    against.push_back(SubtractCutter{ &behind, rooms.Pieces[r].ToWorld, /*Flush*/ true });
            if (against.empty() || pieces[p].Faces.empty())
                continue;
            // What the union left of it exists only in world space.
            const BrushMesh united = result.Changed[p] != 0 ? pieces[p] : BrushMesh{};
            settle(p, result.Changed[p] != 0 ? PlacedBrush{ &united, Transform3f::Identity() } : rooms.Pieces[p], against);
        }
    }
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
