#include <render/DecalClip.h>

#include <assets/static_mesh/MeshTriangles.h>
#include <math/Mat.h>
#include <math/geometry/3d/ConvexPolygonClip.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/Triangle3d.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace
{
    // Metres. A corner this near a side of the box is on it.
    constexpr float kOnBoxSide = 1.0e-4f;

    // The box's Z, in its own space.
    constexpr Vec3d kOutOfThePicture{ 0.0f, 0.0f, 1.0f };

    // A triangle gains at most one corner from each of the box's six sides.
    constexpr std::size_t kMostCorners = 3 + 6;

    struct DecalCorner
    {
        StaticMeshVertex Vertex;
        // Its place from the box's centre along the box's axes, in metres.
        Vec3d InBox;
    };
    using DecalPolygon = std::vector<DecalCorner>;

    // The surface's own space as the box sees it.
    class SurfaceInBox
    {
    public:
        SurfaceInBox(const Transform3f& surfaceToWorld, const DecalBox& box)
            : Linear(box.Rotation.Conjugate().ToMat3() * surfaceToWorld.ToMat3())
            , Origin(box.Rotation.Conjugate().RotateVector(surfaceToWorld.Position - box.Center))
            , PictureUp(Linear.Data[1][0], Linear.Data[1][1], Linear.Data[1][2]) // Linear's second row
            , Handedness(Linear.Determinant() < 0.0f ? -1.0f : 1.0f)
        {
        }

        [[nodiscard]] Vec3d PointInBox(const Vec3d& onSurface) const { return Linear * onSurface + Origin; }

        // A triangle's normal along the box's axes, as long as twice its area. A mirrored surface has its
        // triangles wound the other way round.
        [[nodiscard]] Vec3d AreaNormalInBox(const DecalPolygon& triangle) const
        {
            const Vec3d& first = triangle[0].InBox;
            return (triangle[1].InBox - first).Cross(triangle[2].InBox - first) * Handedness;
        }

        // Along the surface toward the picture's right. The picture's v runs down it, so its bitangent does too.
        [[nodiscard]] Vec4 TangentAt(const Vec3d& normal) const
        {
            const Vec3d right = UnitOr(PictureUp.Cross(normal) * Handedness, OrthonormalBasisOf(normal).first);
            return Vec4(right.X, right.Y, right.Z, -Handedness);
        }

    private:
        Mat<3, 3> Linear;
        Vec3d Origin;
        // The picture's up, as a direction in the surface's own space.
        Vec3d PictureUp;
        float Handedness;
    };

    std::uint16_t LerpUnorm16(std::uint16_t from, std::uint16_t to, float along)
    {
        const float start = static_cast<float>(from);
        return static_cast<std::uint16_t>(std::lround(start + (static_cast<float>(to) - start) * along));
    }

    // Where an edge leaves the box. Measured from its end inside, so two triangles that share the edge
    // are cut at the same point and no gap opens between them.
    DecalCorner MeetBoxSide(const DecalCorner& from, const DecalCorner& to, float fromDistance, float toDistance)
    {
        const bool leaving = fromDistance > 0.0f;
        const DecalCorner& inside = leaving ? from : to;
        const DecalCorner& outside = leaving ? to : from;
        const float along = (leaving ? fromDistance : toDistance) / std::abs(fromDistance - toDistance);

        DecalCorner met = inside;
        met.InBox = Vec3d::Lerp(inside.InBox, outside.InBox, along);
        met.Vertex.Position = Vec3d::Lerp(inside.Vertex.Position, outside.Vertex.Position, along);
        met.Vertex.Normal =
            UnitOr(Vec3d::Lerp(inside.Vertex.Normal, outside.Vertex.Normal, along), inside.Vertex.Normal);
        met.Vertex.LightmapU = LerpUnorm16(inside.Vertex.LightmapU, outside.Vertex.LightmapU, along);
        met.Vertex.LightmapV = LerpUnorm16(inside.Vertex.LightmapV, outside.Vertex.LightmapV, along);
        return met;
    }

    void CutToBoxSides(DecalPolygon& polygon, const Vec3d& halfSize, DecalPolygon& scratch)
    {
        for (int axis = 0; axis < 3; ++axis)
            for (const float side : { -1.0f, 1.0f })
            {
                const auto distanceInside = [&](const DecalCorner& corner) { return halfSize[axis] - side * corner.InBox[axis]; };
                ClipConvexPolygonWithoutSliversInto(polygon, distanceInside, kOnBoxSide, MeetBoxSide, scratch);
                polygon.swap(scratch);
            }
    }

    Vec2d PictureCoordinates(const Vec3d& inBox, const DecalBox& box)
    {
        // A corner counted as on a side may stand just past it, and the next picture in the texture begins there.
        const float across = std::clamp(0.5f + inBox.X / box.Size.X, 0.0f, 1.0f);
        const float down = std::clamp(0.5f - inBox.Y / box.Size.Y, 0.0f, 1.0f);
        return box.Picture.Position + Vec2d(across * box.Picture.Size.X, down * box.Picture.Size.Y);
    }

    void AppendPolygon(const DecalPolygon& polygon, const SurfaceInBox& surface, const DecalBox& box,
                       DecalGeometry& decal)
    {
        const std::size_t first = decal.Vertices.size();
        for (const DecalCorner& corner : polygon)
        {
            StaticMeshVertex& vertex = decal.Vertices.emplace_back(corner.Vertex);
            vertex.Uv0 = PictureCoordinates(corner.InBox, box);
            vertex.Tangent = surface.TangentAt(vertex.Normal);
            decal.Bounds.ExpandToInclude(vertex.Position);
        }
        ForEachFanCorner(polygon.size(), [&](std::size_t corner) {
            decal.Indices.push_back(static_cast<std::uint32_t>(first + corner));
        });
    }
}

Aabb3d BoundsInSurfaceSpace(const DecalBox& box, const Transform3f& surfaceToWorld)
{
    const Vec3d center = box.Center - surfaceToWorld.Position;
    const Vec3d halfSize = box.Size * 0.5f;
    Aabb3d bounds = Aabb3d::Empty();
    for (const float x : { -halfSize.X, halfSize.X })
        for (const float y : { -halfSize.Y, halfSize.Y })
            for (const float z : { -halfSize.Z, halfSize.Z })
            {
                const Vec3d corner = center + box.Rotation.RotateVector(Vec3d(x, y, z));
                bounds.ExpandToInclude(surfaceToWorld.InverseTransformVector(corner));
            }

    // A scale of zero puts every coordinate on that axis at one place in the world, so none can be left out.
    for (int axis = 0; axis < 3; ++axis)
        if (surfaceToWorld.Scale[axis] == 0.0f)
        {
            bounds.Min[axis] = std::numeric_limits<float>::lowest();
            bounds.Max[axis] = std::numeric_limits<float>::max();
        }
    return bounds;
}

DecalGeometry ClipToDecalBox(const DecalSurface& surface, const DecalBox& box)
{
    const SurfaceInBox surfaceInBox(surface.ToWorld, box);
    const float leastCosine = std::cos(box.LargestFacingAngle);
    DecalGeometry decal;
    DecalPolygon polygon;
    DecalPolygon scratch;
    polygon.reserve(kMostCorners);
    scratch.reserve(kMostCorners);
    for (std::size_t first = 0; first + 2 < surface.Indices.size(); first += 3)
    {
        polygon.clear();
        for (const std::uint32_t index : surface.Indices.subspan(first, 3))
        {
            const StaticMeshVertex& vertex = surface.Vertices[index];
            polygon.push_back({ .Vertex = vertex, .InBox = surfaceInBox.PointInBox(vertex.Position) });
        }
        if (!FacesDirection(surfaceInBox.AreaNormalInBox(polygon), kOutOfThePicture, leastCosine))
            continue;
        CutToBoxSides(polygon, box.Size * 0.5f, scratch);
        AppendPolygon(polygon, surfaceInBox, box, decal);
    }
    return decal;
}

DecalGeometry ClipMeshToDecalBox(const MeshTriangles& mesh, std::uint32_t sections, const Transform3f& toWorld,
                                 const DecalBox& box)
{
    CopiedTriangles nearby;
    mesh.AppendMeeting(BoundsInSurfaceSpace(box, toWorld), sections, nearby);
    return ClipToDecalBox({ .Vertices = nearby.Vertices, .Indices = nearby.Indices, .ToWorld = toWorld }, box);
}
