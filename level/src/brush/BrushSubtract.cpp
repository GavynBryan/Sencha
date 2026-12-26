#include "BrushSubtract.h"

#include "BrushBounds.h"
#include "PlanarRegion.h"
#include "PointGrid.h"
#include "PointPool.h"
#include "SolidFaces.h"
#include "BrushTessellation.h"
#include "SolidBoolean.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    constexpr float kMintedOnEdge = 1e-5f;
    // How far from opposite two faces' normals may be and still lie flush.
    constexpr double kFlushAngle = 1e-6;
    enum class Mode : std::uint8_t
    {
        Carve, // a closed solid: the cutters' volume is taken away and reveals drawn
        Open,  // a closed room: its walls open where cutters meet them
        Trim,  // an open brush: each face loses what lies inside a cutter or flush behind it
    };
    // The share of an inward target's surface it must lose to count as opened:
    // far above the rounding of retriangulating the same faces.
    constexpr double kOpenedArea = 1e-9;

    // The values coordinates on one axis may take: the target's own, then, for
    // the cutters' that none of those is near, one value per run of values
    // within kSubtractSnap of its lowest. Built from all of them at once, so
    // the order the cutters come in changes nothing.
    class AxisSnap
    {
    public:
        AxisSnap(std::vector<double> target, std::vector<double> cutters) : Target(std::move(target))
        {
            std::ranges::sort(Target);
            std::ranges::sort(cutters);
            for (const double value : cutters)
                if (!Near(Target, value).has_value() && (Shared.empty() || value - Shared.back() > kSubtractSnap))
                    Shared.push_back(value);
        }
        [[nodiscard]] double Snap(double value) const
        {
            return Near(Target, value).value_or(Near(Shared, value).value_or(value));
        }

    private:
        // The nearest of `sorted` within the snap.
        static std::optional<double> Near(const std::vector<double>& sorted, double value)
        {
            const auto above = std::ranges::lower_bound(sorted, value);
            std::optional<double> best;
            if (above != sorted.end() && *above - value <= kSubtractSnap)
                best = *above;
            if (above != sorted.begin() && value - *(above - 1) <= kSubtractSnap
                && (!best.has_value() || value - *(above - 1) < *best - value))
                best = *(above - 1);
            return best;
        }

        std::vector<double> Target;
        std::vector<double> Shared;
    };

    // A closed block whose face 0 is one face's loop at its exact positions,
    // reaching `depth` behind it: what a face of an open brush is cut as, so
    // the solid boolean can answer for a surface with no inside of its own.
    // Only face 0 is ever kept, and nothing behind it reaches face 0, so the
    // depth never shows in a result.
    struct Slab
    {
        BrushMesh           Mesh;
        std::vector<Vec3dd> Positions;
        Vec3dd              Normal; // face 0's, unit
    };

    Slab SlabBehind(std::span<const Vec3dd> loop, double depth)
    {
        const auto n = static_cast<std::uint32_t>(loop.size());
        Slab slab;
        BrushFace front;
        for (std::uint32_t i = 0; i < n; ++i)
        {
            slab.Mesh.Vertices.push_back(BrushVertex{ loop[i].As<float>() });
            front.Loop.push_back(i);
        }
        const Vec3dd normal = BrushFaceNewellVector(slab.Mesh, front).Normalized();
        slab.Normal = normal;
        slab.Positions.assign(loop.begin(), loop.end());
        for (std::uint32_t i = 0; i < n; ++i)
        {
            slab.Positions.push_back(loop[i] - normal * depth);
            slab.Mesh.Vertices.push_back(BrushVertex{ slab.Positions.back().As<float>() });
        }
        BrushFace back;
        for (std::uint32_t i = n; i-- > 0;)
            back.Loop.push_back(n + i);
        slab.Mesh.Faces.push_back(std::move(front));
        slab.Mesh.Faces.push_back(std::move(back));
        for (std::uint32_t i = 0; i < n; ++i)
        {
            const std::uint32_t next = (i + 1) % n;
            slab.Mesh.Faces.push_back(BrushFace{ .Loop = { next, i, n + i, n + next } });
        }
        return slab;
    }

    std::vector<Vec3dd> LoopPositions(const BrushFace& face, std::span<const Vec3dd> positions)
    {
        std::vector<Vec3dd> loop;
        for (std::uint32_t v : face.Loop)
            loop.push_back(positions[v]);
        return loop;
    }

    Aabb3d BoundsOf(std::span<const Vec3dd> points)
    {
        Aabb3d bounds = Aabb3d::Empty();
        for (const Vec3dd& p : points)
            bounds.ExpandToInclude(p.As<float>());
        return bounds;
    }

    // Whether two faces of one plane can cover any of the same area: their
    // bounds share more than an edge's worth of it.
    bool ShareArea(const Aabb3d& a, const Aabb3d& b)
    {
        int wide = 0;
        for (int axis = 0; axis < 3; ++axis)
        {
            const double shared = static_cast<double>(std::min(a.Max.AtUnchecked(axis), b.Max.AtUnchecked(axis)))
                - std::max(a.Min.AtUnchecked(axis), b.Min.AtUnchecked(axis));
            if (shared < -kSubtractSnap)
                return false;
            wide += shared > kSubtractSnap;
        }
        return wide >= 2;
    }

    // `p` moved onto the plane when it is within the snap of it.
    Vec3dd SnappedToPlane(const Vec3dd& p, const Vec3dd& normal, const Vec3dd& at)
    {
        const double off = normal.Dot(p - at);
        return std::abs(off) <= kSubtractSnap ? p - normal * off : p;
    }

    struct Placed
    {
        std::vector<Vec3dd> Positions;
    };
}

BrushSubtractResult SubtractFromBrush(const BrushMesh& target, const Transform3f& targetToWorld,
                                      std::span<const SubtractCutter> cutters, std::uint64_t maxTriangles)
{
    BrushSubtractResult result;

    std::array<std::vector<double>, 3> targetValues, cutterValues;
    const auto note = [](std::array<std::vector<double>, 3>& values, const Vec3dd& p) {
        for (int a = 0; a < 3; ++a)
            values[a].push_back(p.AtUnchecked(a));
    };
    Placed targetPlaced;
    targetPlaced.Positions.reserve(target.Vertices.size());
    for (const BrushVertex& v : target.Vertices)
    {
        targetPlaced.Positions.push_back(v.Position.As<double>());
        note(targetValues, targetPlaced.Positions.back());
    }

    std::vector<Placed> cutterPlaced(cutters.size());
    for (std::size_t c = 0; c < cutters.size(); ++c)
    {
        cutterPlaced[c].Positions.reserve(cutters[c].Mesh->Vertices.size());
        for (const BrushVertex& v : cutters[c].Mesh->Vertices)
        {
            const Vec3d local = targetToWorld.InverseTransformPoint(cutters[c].ToWorld.TransformPoint(v.Position));
            cutterPlaced[c].Positions.push_back(local.As<double>());
            note(cutterValues, cutterPlaced[c].Positions.back());
        }
    }
    for (int a = 0; a < 3; ++a)
    {
        const AxisSnap axis(std::move(targetValues[a]), std::move(cutterValues[a]));
        for (Placed& cutter : cutterPlaced)
            for (Vec3dd& p : cutter.Positions)
                p.AtUnchecked(a) = axis.Snap(p.AtUnchecked(a));
    }

    // A closed target is carved, or opened when it is a room; an open one is
    // trimmed a face at a time, each face cut as the front of its own slab.
    const bool closed = BrushIsClosed(target);
    const Mode mode = !closed                                                   ? Mode::Trim
                      : BrushSignedVolume(target, targetPlaced.Positions) < 0.0 ? Mode::Open
                                                                                : Mode::Carve;
    const SolidInput targetInput{ &target, targetPlaced.Positions, mode == Mode::Open };

    // Every solid the cutters bring, and whose each is. A cutter is its own
    // solid. A flush one brings, for each of its faces lying against a face of
    // the target, the room in front of that face, which opens only the faces it
    // lies against. One that draws shared faces brings the block behind each,
    // which takes from a room's face exactly what they share.
    const double reach = BoundsOf(targetPlaced.Positions).Size().Magnitude();
    std::deque<Slab> blocks;
    std::vector<SolidInput> solids;
    std::vector<std::uint32_t> owner;
    std::vector<std::uint32_t> solid;                     // the solids that are cutters themselves
    std::vector<std::vector<std::uint32_t>> against(target.Faces.size()); // per face: blocks lying on it
    // Per face: cut by itself, not through the room's union, which a block on
    // it would reach past and whose tie between shared faces nobody chose.
    std::vector<std::uint8_t> alone(target.Faces.size(), 0);
    std::vector<Vec3dd> faceNormal;
    for (const BrushFace& face : target.Faces)
        faceNormal.push_back(BrushFaceNewellVector(target, face).Normalized());
    // The target's faces in the plane through `at` facing along `normal`.
    const auto facesInPlaneOf = [&](const Vec3dd& normal, const Vec3dd& at) {
        std::vector<std::uint32_t> found;
        for (std::uint32_t f = 0; f < target.Faces.size(); ++f)
            if (faceNormal[f].Dot(normal) > 1.0 - kFlushAngle
                && std::abs(normal.Dot(targetPlaced.Positions[target.Faces[f].Loop.front()] - at)) <= kSubtractSnap)
                found.push_back(f);
        return found;
    };
    const auto layAgainst = [&](std::uint32_t c, Slab block, std::span<const std::uint32_t> faces) {
        for (std::uint32_t f : faces)
            against[f].push_back(static_cast<std::uint32_t>(solids.size()));
        blocks.push_back(std::move(block));
        solids.push_back(SolidInput{ &blocks.back().Mesh, blocks.back().Positions, false });
        owner.push_back(c);
    };
    for (std::uint32_t c = 0; c < cutters.size(); ++c)
    {
        const std::span<const Vec3dd> placed = cutterPlaced[c].Positions;
        if (!cutters[c].Flush)
        {
            const bool inward = BrushSignedVolume(*cutters[c].Mesh, placed) < 0.0;
            solid.push_back(static_cast<std::uint32_t>(solids.size()));
            solids.push_back(SolidInput{ cutters[c].Mesh, placed, inward });
            owner.push_back(c);
            if (mode != Mode::Open)
                continue;
            for (const BrushFace& face : cutters[c].Mesh->Faces)
            {
                std::vector<Vec3dd> loop = LoopPositions(face, placed);
                if (!inward)
                    std::ranges::reverse(loop);
                Slab behind = SlabBehind(loop, reach);
                const Aabb3d bounds = BoundsOf(loop);
                std::vector<std::uint32_t> shared = facesInPlaneOf(behind.Normal, loop.front());
                std::erase_if(shared, [&](std::uint32_t f) {
                    return !ShareArea(bounds, BoundsOf(LoopPositions(target.Faces[f], targetPlaced.Positions)));
                });
                for (std::uint32_t f : shared)
                    alone[f] = 1;
                if (cutters[c].DrawsShared && !shared.empty())
                    layAgainst(c, std::move(behind), shared);
            }
            continue;
        }
        if (mode == Mode::Carve)
            continue;
        for (const BrushFace& face : cutters[c].Mesh->Faces)
        {
            std::vector<Vec3dd> loop = LoopPositions(face, placed);
            std::ranges::reverse(loop);
            Slab room = SlabBehind(loop, reach);
            const std::vector<std::uint32_t> lies = facesInPlaneOf(room.Normal, loop.front());
            for (std::uint32_t f : lies)
                alone[f] = 1;
            if (!lies.empty())
                layAgainst(c, std::move(room), lies);
        }
    }
    result.Removes.assign(cutters.size(), 0);
    if (solids.empty())
    {
        result.Mesh = target;
        return result;
    }

    // `first` with the listed solids, as `placed`, taken away, or united with it; inputs and
    // failure renumbered to the cutters: 0 `first`, c + 1 cutter c.
    const auto solve = [&](const SolidInput& first, std::span<const SolidInput> placed,
                           std::span<const std::uint32_t> listed, bool united) {
        std::vector<SolidInput> inputs{ first };
        for (std::uint32_t i : listed)
            inputs.push_back(placed[i]);
        SolidBooleanResult solved =
            united ? CombineSolids(inputs, {}, maxTriangles)
                   : CombineSolids(std::span(inputs).first(1), std::span(inputs).subspan(1), maxTriangles);
        const auto renumber = [&](std::uint32_t input) { return input == 0 ? 0 : owner[listed[input - 1]] + 1; };
        solved.FailedInput = renumber(solved.FailedInput);
        for (std::uint32_t& input : solved.Boundary.Input)
            input = renumber(input);
        return solved;
    };
    const auto fail = [&](const SolidBooleanResult& solved) {
        result.Status = solved.Status;
        result.FailedInput = solved.FailedInput;
        result.Removes.clear();
        return result;
    };
    // The cutters a solve credits with changing the target: those whose own
    // faces meet a vertex of the target's kept faces, which is where they cut
    // it; every listed one when nothing of the target is kept.
    const auto credit = [&](const SolidTriangles& solved, auto keptTarget, std::span<const std::uint32_t> listed) {
        std::vector<std::uint8_t> kept(solved.Positions.size(), 0);
        bool any = false;
        for (std::size_t t = 0; t < solved.Triangles.size(); ++t)
            if (keptTarget(t))
            {
                any = true;
                for (std::uint32_t v : solved.Triangles[t])
                    kept[v] = 1;
            }
        if (!any)
            for (std::uint32_t i : listed)
                result.Removes[owner[i]] = 1;
        for (std::size_t t = 0; t < solved.Triangles.size(); ++t)
            if (solved.Input[t] > 0 && std::ranges::any_of(solved.Triangles[t], [&](std::uint32_t v) { return kept[v] != 0; }))
                result.Removes[solved.Input[t] - 1] = 1;
    };

    std::vector<std::uint32_t> everything(solids.size());
    for (std::uint32_t i = 0; i < solids.size(); ++i)
        everything[i] = i;
    SolidTriangles boundary;
    if (mode == Mode::Carve)
    {
        SolidBooleanResult solved = solve(targetInput, solids, everything, false);
        if (solved.Status != SolidBooleanStatus::Ok)
            return fail(solved);
        boundary = std::move(solved.Boundary);
        // Removing any volume leaves cutter faces on the boundary, unless it
        // removes everything.
        result.Removes.assign(cutters.size(), boundary.Triangles.empty() ? 1 : 0);
        for (const std::uint32_t input : boundary.Input)
            if (input > 0)
                result.Removes[input - 1] = 1;
    }
    else
    {
        // The target's kept faces, gathered from separate solves: points that
        // differ by rounding are one, so a corner two solves both make is one
        // vertex. The target's own corners come first and so keep their bits.
        boundary.Positions = targetPlaced.Positions;
        PointGrid grid(1.0f);
        for (std::uint32_t v = 0; v < boundary.Positions.size(); ++v)
            grid.Add(v, boundary.Positions[v].As<float>());
        const auto point = [&](const Vec3dd& p) {
            const Vec3d at = p.As<float>();
            std::uint32_t found = kBrushNoElement;
            grid.ForNear(at, static_cast<float>(kSubtractSnap), [&](std::uint32_t v) {
                if (v < found && (boundary.Positions[v] - p).Magnitude() <= kSolidFaceWeld)
                    found = v;
            });
            if (found != kBrushNoElement)
                return found;
            const auto added = static_cast<std::uint32_t>(boundary.Positions.size());
            boundary.Positions.push_back(p);
            grid.Add(added, at);
            return added;
        };
        const auto add = [&](std::uint32_t face, const Vec3dd& a, const Vec3dd& b, const Vec3dd& c) {
            const std::array<std::uint32_t, 3> corners{ point(a), point(b), point(c) };
            if (corners[0] == corners[1] || corners[1] == corners[2] || corners[2] == corners[0])
                return;
            boundary.Triangles.push_back(corners);
            boundary.Input.push_back(0);
            boundary.Face.push_back(face);
        };
        std::vector<std::array<std::uint32_t, 3>> corners;
        // Face f's area, and its triangles added as they are when `keep`.
        const auto faceAsIs = [&](std::uint32_t f, bool keep) {
            const std::vector<Vec3dd> loop = LoopPositions(target.Faces[f], targetPlaced.Positions);
            BrushTriangulateFace(target, target.Faces[f], BrushCollinearVertices::Keep, corners);
            double area = 0.0;
            for (const std::array<std::uint32_t, 3>& tri : corners)
            {
                area += (loop[tri[1]] - loop[tri[0]]).Cross(loop[tri[2]] - loop[tri[0]]).Magnitude() * 0.5;
                if (keep)
                    add(f, loop[tri[0]], loop[tri[1]], loop[tri[2]]);
            }
            return area;
        };
        std::vector<Aabb3d> solidBounds;
        for (const SolidInput& input : solids)
            solidBounds.push_back(BoundsOf(input.Positions));
        // The solids whose bounds meet face f's.
        const auto meeting = [&](std::uint32_t f, std::span<const std::uint32_t> among) {
            const Aabb3d near = PaddedBounds(BoundsOf(LoopPositions(target.Faces[f], targetPlaced.Positions)),
                                             static_cast<float>(kSubtractSnap));
            std::vector<std::uint32_t> meets;
            for (std::uint32_t i : among)
                if (near.Intersects(solidBounds[i]))
                    meets.push_back(i);
            return meets;
        };
        // Face f cut as the front (face 0) of a slab reaching behind it: it
        // loses what lies inside the listed solids or flush against it from behind.
        const auto trimFace = [&](std::uint32_t f, std::span<const std::uint32_t> listed) {
            if (listed.empty())
            {
                (void)faceAsIs(f, true);
                return SolidBooleanResult{};
            }
            const double whole = faceAsIs(f, false);
            const std::vector<Vec3dd> loop = LoopPositions(target.Faces[f], targetPlaced.Positions);
            Slab slab = SlabBehind(loop, BoundsOf(loop).Size().Magnitude() + reach);
            // A face cut alone is cut in its own plane: what is within the snap
            // of the plane is in it, however the plane tilts. Its own corners
            // are put back after.
            std::map<std::array<double, 3>, Vec3dd> corner;
            std::vector<std::vector<Vec3dd>> flattened;
            std::vector<SolidInput> inPlane = solids;
            if (alone[f] != 0)
            {
                flattened.reserve(listed.size());
                for (std::uint32_t i : listed)
                {
                    std::vector<Vec3dd>& flat = flattened.emplace_back();
                    for (const Vec3dd& p : solids[i].Positions)
                        flat.push_back(SnappedToPlane(p, slab.Normal, loop.front()));
                    inPlane[i].Positions = flat;
                }
                for (std::size_t v = 0; v < loop.size(); ++v)
                {
                    Vec3dd& front = slab.Positions[v];
                    front = SnappedToPlane(front, slab.Normal, loop.front());
                    corner.emplace(std::array<double, 3>{ front.X, front.Y, front.Z }, loop[v]);
                }
            }
            SolidBooleanResult solved = solve(SolidInput{ &slab.Mesh, slab.Positions, false }, inPlane, listed, false);
            if (solved.Status != SolidBooleanStatus::Ok)
                return solved;
            SolidTriangles& cut = solved.Boundary;
            if (alone[f] != 0)
                for (Vec3dd& p : cut.Positions)
                {
                    const auto own = corner.find({ p.X, p.Y, p.Z });
                    p = own != corner.end() ? own->second : p;
                }
            const auto front = [&](std::size_t t) { return cut.Input[t] == 0 && cut.Face[t] == 0; };
            double kept = 0.0;
            for (std::size_t t = 0; t < cut.Triangles.size(); ++t)
                if (front(t))
                {
                    kept += SolidTriangleArea(cut, t);
                    add(f, cut.Positions[cut.Triangles[t][0]], cut.Positions[cut.Triangles[t][1]],
                        cut.Positions[cut.Triangles[t][2]]);
                }
            if (kept < whole * (1.0 - kOpenedArea))
                credit(cut, front, listed);
            return solved;
        };

        // Only what reaches behind face f's plane can take from it.
        const auto reachesBehind = [&](std::uint32_t i, std::uint32_t f) {
            const Vec3dd& at = targetPlaced.Positions[target.Faces[f].Loop.front()];
            return std::ranges::any_of(solids[i].Positions, [&](const Vec3dd& p) {
                return faceNormal[f].Dot(p - at) < -kSubtractSnap;
            });
        };
        // Face f trimmed by the blocks lying on it and the solids it meets. An
        // open brush's are all asked, as no union has refused a bad one.
        const auto trimAlone = [&](std::uint32_t f) {
            std::vector<std::uint32_t> listed = against[f];
            for (const std::uint32_t i : meeting(f, solid))
                if (mode == Mode::Trim || reachesBehind(i, f))
                    listed.push_back(i);
            return trimFace(f, listed);
        };

        if (mode == Mode::Trim)
            for (std::uint32_t f = 0; f < target.Faces.size(); ++f)
            {
                const SolidBooleanResult trimmed = trimAlone(f);
                if (trimmed.Status != SolidBooleanStatus::Ok)
                    return fail(trimmed);
            }
        else
        {
            // The room united with every cutter that is a solid, but for the
            // faces cut alone.
            if (!solid.empty())
            {
                const SolidBooleanResult solved = solve(targetInput, solids, solid, true);
                if (solved.Status != SolidBooleanStatus::Ok)
                    return fail(solved);
                const SolidTriangles& united = solved.Boundary;
                const auto keptFace = [&](std::size_t t) {
                    return united.Input[t] == 0 && alone[united.Face[t]] == 0;
                };
                std::vector<double> kept(target.Faces.size(), 0.0);
                for (std::size_t t = 0; t < united.Triangles.size(); ++t)
                    if (keptFace(t))
                        kept[united.Face[t]] += SolidTriangleArea(united, t);
                bool opened = false;
                for (std::uint32_t f = 0; f < target.Faces.size(); ++f)
                {
                    if (alone[f] != 0)
                        continue;
                    opened = opened || kept[f] < faceAsIs(f, false) * (1.0 - kOpenedArea);
                    // A face gone whole has no edge left to show who took it.
                    if (kept[f] == 0.0)
                        for (std::uint32_t i : meeting(f, solid))
                            result.Removes[owner[i]] = 1;
                }
                if (opened)
                    credit(united, keptFace, solid);
                // Its faces leave the union facing out of the inside; turned
                // back, they face into it as the target's faces do.
                for (std::size_t t = 0; t < united.Triangles.size(); ++t)
                    if (keptFace(t))
                        add(united.Face[t], united.Positions[united.Triangles[t][0]],
                            united.Positions[united.Triangles[t][2]], united.Positions[united.Triangles[t][1]]);
            }
            for (std::uint32_t f = 0; f < target.Faces.size(); ++f)
            {
                if (solid.empty() && alone[f] == 0)
                    (void)faceAsIs(f, true);
                if (alone[f] == 0)
                    continue;
                const SolidBooleanResult trimmed = trimAlone(f);
                if (trimmed.Status != SolidBooleanStatus::Ok)
                    return fail(trimmed);
            }
        }
    }
    if (std::ranges::none_of(result.Removes, [](std::uint8_t removes) { return removes != 0; }))
    {
        result.Mesh = target;
        return result;
    }
    BrushMesh& out = result.Mesh;
    result.ToSource.Faces = BrushElementMapKind::Table;
    result.ToSource.Vertices = BrushElementMapKind::Table;
    if (std::ranges::none_of(boundary.Input, [&](std::uint32_t input) { return mode == Mode::Carve || input == 0; }))
        return result;

    const std::vector<SolidFaceGroup> groups = GroupSolidFaces(
        boundary, [&](std::uint32_t t) { return mode == Mode::Carve || boundary.Input[t] == 0; });
    // (the cutters' own faces, outside a carve, are theirs to draw)

    std::uint32_t largestFace = 0;
    double largestSize = -1.0; // squared Newell length orders faces as area does
    for (std::uint32_t f = 0; f < target.Faces.size(); ++f)
    {
        const double size = BrushFaceNewellVector(target, target.Faces[f]).SqrMagnitude();
        if (size > largestSize)
        {
            largestSize = size;
            largestFace = f;
        }
    }

    PointPool<Vec3d> minted(kSolidFaceWeld); // points a bridge mints, shared by every piece naming them
    SolidFaceVertices vertices(boundary, minted, target, out);
    for (const SolidFaceGroup& group : groups)
    {
        const std::optional<SolidFaceRegion> region = SolidFaceRegionOf(boundary, group.Triangles, minted);
        if (!region.has_value())
        {
            result.Status = SolidBooleanStatus::Rejected;
            result.Mesh = {};
            result.ToSource = {};
            return result;
        }
        if (region->Pieces.empty())
            continue;
        const Vec3dd& normal = region->Normal;

        FaceMaterial material;
        std::uint32_t source = kBrushNoElement;
        if (group.Input == 0)
        {
            material = target.Faces[group.Face].Material;
            source = group.Face;
        }
        else
        {
            const SubtractCutter& cutter = cutters[group.Input - 1];
            const BrushFace& cutterFace = cutter.Mesh->Faces[group.Face];
            std::vector<Vec3d> revealPositions;
            for (const std::vector<std::uint32_t>& loop : region->Loops)
                for (std::uint32_t v : loop)
                    revealPositions.push_back(boundary.Positions[v].As<float>());
            const Vec3d revealNormal = normal.As<float>();
            if (cutterFace.Material.Material.Path.empty())
            {
                const FaceMaterial& largest = target.Faces[largestFace].Material;
                material.Material = largest.Material;
                material.Uv = UvProjectionForNormal(revealNormal, /*worldAligned*/ true);
                material.Uv.Scale = largest.Uv.Scale;
            }
            else
            {
                const UvProjection inTarget = UvProjectionBetween(cutterFace.Material.Uv, cutter.ToWorld, targetToWorld);
                material.Material = cutterFace.Material.Material;
                material.Uv = MirrorFaceProjection(inTarget, revealNormal * -1.0f, revealNormal, revealPositions);
            }
        }

        for (const std::vector<std::uint32_t>& piece : region->Pieces)
        {
            BrushFace face;
            face.Material = material;
            for (const std::uint32_t point : piece)
                face.Loop.push_back(vertices.Vertex(point));
            out.Faces.push_back(std::move(face));
            result.ToSource.FaceTable.push_back(source);
        }
    }
    result.ToSource.VertexTable = vertices.SourceOf();

    for (const std::uint32_t vertex : vertices.MintedVertices())
        InsertOnCollinearEdges(out, vertex, kMintedOnEdge);
    // A face cut alone does not know where its neighbours' cuts meet its edges.
    if (mode == Mode::Open && std::ranges::any_of(alone, [](std::uint8_t a) { return a != 0; }))
        for (std::uint32_t vertex = 0; vertex < out.Vertices.size(); ++vertex)
            InsertOnCollinearEdges(out, vertex, kMintedOnEdge);

    for (BrushFace& face : out.Faces)
        face.Normal = BrushComputeFaceNormal(out, face);

    CarrySoftEdges(target, out, result.ToSource.FaceTable, kMintedOnEdge);
    return result;
}
