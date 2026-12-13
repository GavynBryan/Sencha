#include "BrushMesh.h"

#include <core/hash/Fnv1a.h>

#include <algorithm>
#include <map>
#include <unordered_map>
#include <cmath>

namespace
{
// Newell's method: robust for non-planar / concave polygons, and orientation
// follows the loop winding (CCW → outward by right-hand rule). Corner i is
// positionOf((start + i) % n). Products accumulate in double so exactly
// axis-aligned faces stay exactly axis-aligned.
template <typename PositionOf>
Vec3dd NewellVector(std::size_t n, std::size_t start, PositionOf&& positionOf)
{
    if (n < 3)
        return Vec3dd{ 0.0, 0.0, 0.0 };
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const Vec3d a = positionOf((start + i) % n);
        const Vec3d b = positionOf((start + i + 1) % n);
        x += (static_cast<double>(a.Y) - b.Y) * (static_cast<double>(a.Z) + b.Z);
        y += (static_cast<double>(a.Z) - b.Z) * (static_cast<double>(a.X) + b.X);
        z += (static_cast<double>(a.X) - b.X) * (static_cast<double>(a.Y) + b.Y);
    }
    return Vec3dd{ x, y, z };
}

// A cyclic loop rotation is the same polygon. Start at its lowest vertex index
// so choosing another tessellation fan cannot alter the normal via a different
// floating-point reduction order.
template <typename PositionOf>
Vec3dd FaceNewellVector(const BrushFace& face, PositionOf&& positionOf)
{
    const std::size_t start = static_cast<std::size_t>(std::ranges::min_element(face.Loop) - face.Loop.begin());
    return NewellVector(face.Loop.size(), start,
                        [&](std::size_t corner) { return positionOf(face.Loop[corner]); });
}

template <typename PositionOf>
double SignedVolume(const BrushMesh& mesh, PositionOf&& positionOf)
{
    double volume = 0.0;
    for (const BrushFace& face : mesh.Faces)
    {
        const std::vector<std::uint32_t>& loop = face.Loop;
        if (loop.size() < 3)
            continue;
        const Vec3dd p0 = positionOf(loop[0]);
        for (std::size_t i = 1; i + 1 < loop.size(); ++i)
            volume += p0.Dot(positionOf(loop[i]).Cross(positionOf(loop[i + 1])));
    }
    return volume / 6.0;
}
}

Vec3dd BrushFaceNewellVector(const BrushMesh& mesh, const BrushFace& face)
{
    return FaceNewellVector(face, [&](std::uint32_t v) { return mesh.Vertices[v].Position; });
}

Vec3dd BrushFaceNewellVector(const BrushMesh& mesh, const BrushFace& face, const Transform3f& transform)
{
    return FaceNewellVector(face, [&](std::uint32_t v) { return transform.TransformPoint(mesh.Vertices[v].Position); });
}

Vec3dd PolygonNewellVector(std::span<const Vec3d> points)
{
    return NewellVector(points.size(), 0, [&](std::size_t corner) { return points[corner]; });
}

bool BrushIsClosed(const BrushMesh& mesh)
{
    std::unordered_map<std::uint64_t, int> counts;
    for (const BrushFace& face : mesh.Faces)
        for (std::size_t i = 0; i < face.Loop.size(); ++i)
        {
            const std::uint32_t a = face.Loop[i];
            const std::uint32_t b = face.Loop[(i + 1) % face.Loop.size()];
            ++counts[(static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b)];
        }
    return std::ranges::all_of(counts, [](const auto& entry) { return entry.second == 2; });
}

double BrushSignedVolume(const BrushMesh& mesh)
{
    return SignedVolume(mesh, [&](std::uint32_t v) { return mesh.Vertices[v].Position.As<double>(); });
}

double BrushSignedVolume(const BrushMesh& mesh, std::span<const Vec3dd> positions)
{
    return SignedVolume(mesh, [&](std::uint32_t v) { return positions[v]; });
}

Vec3d BrushComputeFaceNormal(const BrushMesh& mesh, const BrushFace& face)
{
    const Vec3dd newell = BrushFaceNewellVector(mesh, face);
    const Vec3d normal = newell.As<float>();
    if (normal.SqrMagnitude() <= 0.0f)
        return Vec3d{ 0.0f, 0.0f, 0.0f };
    return normal.Normalized();
}

bool BrushFacesCoplanar(const BrushMesh& mesh, std::uint32_t a, std::uint32_t b)
{
    return std::abs(BrushComputeFaceNormal(mesh, mesh.Faces[a])
                        .Dot(BrushComputeFaceNormal(mesh, mesh.Faces[b])))
        > 0.99f;
}

Vec3d BrushFaceCentroid(const BrushMesh& mesh, const BrushFace& face)
{
    Vec3d sum{ 0.0f, 0.0f, 0.0f };
    if (face.Loop.empty())
        return sum;
    for (std::uint32_t index : face.Loop)
        sum += mesh.Vertices[index].Position;
    return sum * (1.0f / static_cast<float>(face.Loop.size()));
}

Vec3d BrushMeshCentroid(const BrushMesh& mesh)
{
    Vec3d sum{ 0.0f, 0.0f, 0.0f };
    if (mesh.Vertices.empty())
        return sum;
    for (const BrushVertex& vertex : mesh.Vertices)
        sum += vertex.Position;
    return sum * (1.0f / static_cast<float>(mesh.Vertices.size()));
}

Aabb3d BrushComputeBounds(const BrushMesh& mesh)
{
    Aabb3d bounds = Aabb3d::Empty();
    for (const BrushVertex& vertex : mesh.Vertices)
        bounds.ExpandToInclude(vertex.Position);
    return bounds;
}

bool BrushEdgeIsSoft(const BrushMesh& mesh, std::uint32_t a, std::uint32_t b)
{
    const std::array<std::uint32_t, 2> key = BrushSoftEdgeKey(a, b);
    return std::find(mesh.SoftEdges.begin(), mesh.SoftEdges.end(), key) != mesh.SoftEdges.end();
}

void BrushSetEdgeSoft(BrushMesh& mesh, std::uint32_t a, std::uint32_t b, bool soft)
{
    const std::array<std::uint32_t, 2> key = BrushSoftEdgeKey(a, b);
    const auto it = std::find(mesh.SoftEdges.begin(), mesh.SoftEdges.end(), key);
    if (soft && it == mesh.SoftEdges.end())
        mesh.SoftEdges.push_back(key);
    else if (!soft && it != mesh.SoftEdges.end())
        mesh.SoftEdges.erase(it);
}

void BrushSplitSoftEdge(BrushMesh& mesh, std::uint32_t a, std::uint32_t b, std::uint32_t middle)
{
    if (!BrushEdgeIsSoft(mesh, a, b))
        return;
    BrushSetEdgeSoft(mesh, a, b, false);
    BrushSetEdgeSoft(mesh, a, middle, true);
    BrushSetEdgeSoft(mesh, middle, b, true);
}

std::vector<BrushMesh> BrushConnectedComponents(const BrushMesh& mesh)
{
    // Faces sharing an undirected edge are one shell; flood over that.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::size_t>> byEdge;
    for (std::size_t f = 0; f < mesh.Faces.size(); ++f)
    {
        const std::vector<std::uint32_t>& loop = mesh.Faces[f].Loop;
        for (std::size_t i = 0; i < loop.size(); ++i)
        {
            const std::uint32_t a = loop[i];
            const std::uint32_t b = loop[(i + 1) % loop.size()];
            byEdge[{ std::min(a, b), std::max(a, b) }].push_back(f);
        }
    }
    std::vector<int> shellOf(mesh.Faces.size(), -1);
    int shells = 0;
    for (std::size_t seed = 0; seed < mesh.Faces.size(); ++seed)
    {
        if (shellOf[seed] >= 0)
            continue;
        std::vector<std::size_t> stack{ seed };
        shellOf[seed] = shells;
        while (!stack.empty())
        {
            const std::size_t f = stack.back();
            stack.pop_back();
            const std::vector<std::uint32_t>& loop = mesh.Faces[f].Loop;
            for (std::size_t i = 0; i < loop.size(); ++i)
            {
                const std::uint32_t a = loop[i];
                const std::uint32_t b = loop[(i + 1) % loop.size()];
                for (std::size_t g : byEdge[{ std::min(a, b), std::max(a, b) }])
                    if (shellOf[g] < 0)
                    {
                        shellOf[g] = shells;
                        stack.push_back(g);
                    }
            }
        }
        ++shells;
    }

    std::vector<BrushMesh> out(static_cast<std::size_t>(shells));
    std::vector<std::vector<std::uint32_t>> remap(out.size(), std::vector<std::uint32_t>(mesh.Vertices.size(), 0xFFFFFFFFu));
    for (std::size_t f = 0; f < mesh.Faces.size(); ++f)
    {
        BrushMesh& shell = out[static_cast<std::size_t>(shellOf[f])];
        std::vector<std::uint32_t>& map = remap[static_cast<std::size_t>(shellOf[f])];
        BrushFace face = mesh.Faces[f];
        for (std::uint32_t& index : face.Loop)
        {
            if (map[index] == 0xFFFFFFFFu)
            {
                map[index] = static_cast<std::uint32_t>(shell.Vertices.size());
                shell.Vertices.push_back(mesh.Vertices[index]);
            }
            index = map[index];
        }
        shell.Faces.push_back(std::move(face));
    }
    // Soft edges follow their vertices.
    for (const auto& soft : mesh.SoftEdges)
        for (std::size_t s = 0; s < out.size(); ++s)
            if (remap[s][soft[0]] != 0xFFFFFFFFu && remap[s][soft[1]] != 0xFFFFFFFFu)
                out[s].SoftEdges.push_back(BrushSoftEdgeKey(remap[s][soft[0]], remap[s][soft[1]]));
    return out;
}

std::uint64_t BrushGeometrySignature(const BrushMesh& mesh)
{
    std::uint64_t h = kFnv1aOffsetBasis;
    HashFnv1aValue(h, static_cast<std::uint64_t>(mesh.Vertices.size()));
    for (const BrushVertex& vertex : mesh.Vertices)
        HashFnv1aValue(h, vertex.Position);
    HashFnv1aValue(h, static_cast<std::uint64_t>(mesh.Faces.size()));
    for (const BrushFace& face : mesh.Faces)
    {
        HashFnv1aValue(h, static_cast<std::uint64_t>(face.Loop.size()));
        for (const std::uint32_t index : face.Loop)
            HashFnv1aValue(h, index);
    }
    HashFnv1aValue(h, static_cast<std::uint64_t>(mesh.SoftEdges.size()));
    for (const auto& edge : mesh.SoftEdges)
        HashFnv1aValue(h, edge);
    return h;
}

std::uint64_t BrushMaterialSignature(const BrushMesh& mesh)
{
    std::uint64_t h = kFnv1aOffsetBasis;
    for (const BrushFace& face : mesh.Faces)
    {
        const FaceMaterial& material = face.Material;
        HashFnv1aBytes(h, material.Material.Path.data(), material.Material.Path.size());
        HashFnv1aByte(h, 0);
        HashFnv1aValue(h, material.Uv.AxisU);
        HashFnv1aValue(h, material.Uv.AxisV);
        HashFnv1aValue(h, material.Uv.Scale);
        HashFnv1aValue(h, material.Uv.Offset);
        HashFnv1aValue(h, material.Uv.Rotation);
        HashFnv1aByte(h, material.Uv.WorldAligned ? 1 : 0);
    }
    return h;
}

std::uint64_t BrushMeshSignature(const BrushMesh& mesh)
{
    std::uint64_t h = BrushGeometrySignature(mesh);
    HashFnv1aValue(h, BrushMaterialSignature(mesh));
    return h;
}

std::vector<std::array<std::uint32_t, 2>> BrushEdgePairs(const BrushMesh& mesh)
{
    std::vector<std::array<std::uint32_t, 2>> pairs;
    std::size_t loopEntries = 0;
    for (const BrushFace& face : mesh.Faces)
        loopEntries += face.Loop.size();
    pairs.reserve(loopEntries);
    for (const BrushFace& face : mesh.Faces)
    {
        const std::size_t n = face.Loop.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const std::uint32_t origin = face.Loop[i];
            const std::uint32_t target = face.Loop[(i + 1) % n];
            if (origin >= mesh.Vertices.size() || target >= mesh.Vertices.size() || origin == target)
                continue;
            pairs.push_back(BrushSoftEdgeKey(origin, target));
        }
    }
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    return pairs;
}
