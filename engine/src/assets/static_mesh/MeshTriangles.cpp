#include <assets/static_mesh/MeshTriangles.h>

#include <assets/static_mesh/MeshGeometry.h>
#include <math/Mat.h>

#include <algorithm>
#include <cmath>

MeshTriangles::MeshTriangles(const MeshGeometry& geometry)
{
    Vertices.reserve(geometry.Vertices.size());
    for (const StaticMeshVertex& vertex : geometry.Vertices)
        Vertices.push_back({ .Position = vertex.Position, .Normal = vertex.Normal,
                             .LightmapU = vertex.LightmapU, .LightmapV = vertex.LightmapV });

    Indices.reserve(geometry.Indices.size());
    SectionOfTriangle.reserve(geometry.Indices.size() / 3);
    for (std::size_t section = 0; section < geometry.Sections.size(); ++section)
    {
        const StaticMeshSection& drawn = geometry.Sections[section];
        const std::size_t triangles = drawn.IndexCount / 3;
        const auto first = geometry.Indices.begin() + drawn.IndexOffset;
        Indices.insert(Indices.end(), first, first + static_cast<std::ptrdiff_t>(triangles * 3));
        SectionOfTriangle.insert(SectionOfTriangle.end(), triangles, static_cast<std::uint8_t>(section));
    }

    std::vector<BoundsTreeItem> items;
    items.reserve(SectionOfTriangle.size());
    for (std::uint32_t triangle = 0; triangle < SectionOfTriangle.size(); ++triangle)
    {
        const Triangle3d positions = PositionsOf(triangle);
        items.push_back({ .Bounds = BoundsOf(positions), .Centre = CentroidOf(positions) });
    }
    Tree.Build(items);
}

std::size_t MeshTriangles::Bytes() const
{
    return Vertices.size() * sizeof(Vertex) + Indices.size() * sizeof(Indices[0]) + SectionOfTriangle.size()
         + Tree.Bytes();
}

std::span<const std::uint32_t> MeshTriangles::IndicesOf(std::uint32_t triangle) const
{
    return std::span(Indices).subspan(std::size_t{ triangle } * 3, 3);
}

Triangle3d MeshTriangles::PositionsOf(std::uint32_t triangle) const
{
    const std::span<const std::uint32_t> indices = IndicesOf(triangle);
    return { Vertices[indices[0]].Position, Vertices[indices[1]].Position, Vertices[indices[2]].Position };
}

bool MeshTriangles::IsInSections(std::uint32_t triangle, std::uint32_t sectionMask) const
{
    return (sectionMask >> SectionOfTriangle[triangle] & 1u) != 0;
}

void MeshTriangles::AppendMeeting(const Aabb3d& bounds, std::uint32_t sectionMask, CopiedTriangles& out) const
{
    std::vector<std::uint32_t> found;
    Tree.VisitMeeting(bounds, [&](std::uint32_t triangle) {
        if (IsInSections(triangle, sectionMask) && BoundsOf(PositionsOf(triangle)).Intersects(bounds))
            found.push_back(triangle);
    });
    std::ranges::sort(found);

    for (const std::uint32_t triangle : found)
        for (const std::uint32_t index : IndicesOf(triangle))
        {
            const Vertex& kept = Vertices[index];
            out.Indices.push_back(static_cast<std::uint32_t>(out.Vertices.size()));
            out.Vertices.push_back({ .Position = kept.Position, .Normal = kept.Normal,
                                     .LightmapU = kept.LightmapU, .LightmapV = kept.LightmapV });
        }
}

std::optional<FacingPoint> MeshTriangles::NearestFacing(const FacingPointQuery& query, const Transform3f& toWorld,
                                                        std::uint32_t sectionMask) const
{
    // Relative to the mesh's position, along the world's axes, to keep precision far from the world's origin.
    const Vec3d relativeFrom = query.From - toWorld.Position;
    const Mat<3, 3> axes = toWorld.ToMat3();
    const float windingSign = axes.Determinant() < 0.0f ? -1.0f : 1.0f;
    const float leastCosine = std::cos(query.LargestFacingAngle);
    const Vec3d& scale = toWorld.Scale;
    const float leastScale = std::min({ std::abs(scale.X), std::abs(scale.Y), std::abs(scale.Z) });

    std::optional<FacingPoint> nearest;
    float nearestDistance = query.Reach;
    // A metre of the mesh is at least leastScale metres of the world. Pressed flat, that is none, and the reach
    // has no end.
    const auto reachInMesh = [&] { return nearestDistance / leastScale; };
    Tree.VisitNear(toWorld.InverseTransformPoint(query.From), reachInMesh, [&](std::uint32_t triangle) {
        if (!IsInSections(triangle, sectionMask))
            return;
        const Triangle3d inMesh = PositionsOf(triangle);
        const Triangle3d placed{ axes * inMesh.V0, axes * inMesh.V1, axes * inMesh.V2 };
        const Vec3d areaNormal = AreaNormalOf(placed) * windingSign;
        if (!FacesDirection(areaNormal, query.WantedNormal, leastCosine))
            return;
        const Vec3d point = NearestPointOnTriangle(relativeFrom, placed);
        const float distance = Vec3d::Distance(relativeFrom, point);
        if (distance >= nearestDistance)
            return;
        nearestDistance = distance;
        nearest = FacingPoint{ .Position = toWorld.Position + point, .Normal = areaNormal.Normalized() };
    });
    return nearest;
}
