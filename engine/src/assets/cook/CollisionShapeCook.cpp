#include <assets/cook/CollisionShapeCook.h>

#include "../../physics/JoltStartup.h"
#include "../../physics/TriangleMeshShape.h"

#include <physics/PhysicsTypes.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <set>
#include <sstream>

#include <Jolt/Jolt.h>

#include <Jolt/Core/StreamWrapper.h>
#include <Jolt/Geometry/ConvexHullBuilder.h>
#include <Jolt/Math/Float3.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>

namespace
{
// A triangle by its corners, whichever of them comes first.
using TriangleCorners = std::array<std::array<float, 3>, 3>;

TriangleCorners CornersOf(const JPH::Triangle& triangle)
{
    TriangleCorners corners;
    for (std::size_t i = 0; i < corners.size(); ++i)
        corners[i] = { triangle.mV[i].x, triangle.mV[i].y, triangle.mV[i].z };
    std::ranges::rotate(corners, std::ranges::min_element(corners));
    return corners;
}
} // namespace

std::vector<std::byte> BakeCollisionBlob(
    std::span<const Vec3d> positions,
    std::span<const uint32_t> indices,
    std::span<const std::uint8_t> triangleSurfaces,
    std::string* error)
{
    EnsureJoltRegistered(); // Jolt allocation needs its allocator installed

    if (indices.size() < 3)
    {
        if (error != nullptr)
            *error = "collision cook: fewer than one triangle";
        return {};
    }

    const auto corner = [&](std::size_t i) {
        const Vec3d& p = positions[indices[i]];
        return JPH::Float3(p.X, p.Y, p.Z);
    };
    JPH::TriangleList triangles;
    triangles.reserve(indices.size() / 3);
    std::set<TriangleCorners> laid;
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        const std::size_t triangle = i / 3;
        const JPH::uint32 surface = triangle < triangleSurfaces.size() ? triangleSurfaces[triangle] : 0;
        const JPH::Triangle made(corner(i), corner(i + 1), corner(i + 2), surface);
        // Two brushes in one place: a face kept twice would make its edges ones a body catches on.
        if (laid.insert(CornersOf(made)).second)
            triangles.push_back(made);
    }

    // Only corners the cook gave one position: a wider share would move the
    // level's geometry and hide a seam the cook left open.
    JPH::MeshShapeSettings settings = TriangleMeshSettings(triangles, 0.0f);
    // Only their number is checked here; the blob keeps each triangle's index and no material.
    settings.mMaterials.resize(kMaxSurfacesOfMesh, JPH::PhysicsMaterial::sDefault);
    const JPH::Shape::ShapeResult result = settings.Create();
    if (result.HasError())
    {
        if (error != nullptr)
            *error = std::string("collision cook: ") + result.GetError().c_str();
        return {};
    }

    std::ostringstream stream(std::ios::binary);
    JPH::StreamOutWrapper out(stream);
    result.Get()->SaveBinaryState(out);

    const std::string serialized = stream.str();
    std::vector<std::byte> blob(serialized.size());
    std::memcpy(blob.data(), serialized.data(), serialized.size());
    return blob;
}

std::vector<Vec3d> CookConvexHullTriangles(std::span<const Vec3d> points, std::string* error)
{
    EnsureJoltRegistered();
    const auto fail = [&](std::string message) {
        if (error != nullptr)
            *error = "convex hull: " + std::move(message);
        return std::vector<Vec3d>{};
    };
    if (points.size() < 4)
        return fail("fewer than four points");

    JPH::ConvexHullBuilder::Positions positions;
    positions.reserve(points.size());
    for (const Vec3d& p : points)
        positions.push_back(JPH::Vec3(p.X, p.Y, p.Z));
    JPH::ConvexHullBuilder builder(positions);
    const char* reason = nullptr;
    // Points within this of the hull add nothing to it: the brush weld tolerance.
    constexpr float kOnHull = 1e-4f;
    if (builder.Initialize(INT_MAX, kOnHull, reason) != JPH::ConvexHullBuilder::EResult::Success)
        return fail(reason != nullptr ? reason : "the points enclose no volume");
    JPH::Vec3 centre;
    float volume = 0.0f;
    builder.GetCenterOfMassAndVolume(centre, volume);
    if (!(volume > 0.0f))
        return fail("the points enclose no volume");

    // Jolt winds each face counter-clockwise seen from outside; a fan keeps that.
    std::vector<Vec3d> triangles;
    for (const JPH::ConvexHullBuilder::Face* face : builder.GetFaces())
    {
        const JPH::ConvexHullBuilder::Edge* first = face->mFirstEdge;
        for (const JPH::ConvexHullBuilder::Edge* edge = first->mNextEdge; edge->mNextEdge != first;
             edge = edge->mNextEdge)
        {
            triangles.push_back(points[static_cast<std::size_t>(first->mStartIdx)]);
            triangles.push_back(points[static_cast<std::size_t>(edge->mStartIdx)]);
            triangles.push_back(points[static_cast<std::size_t>(edge->mNextEdge->mStartIdx)]);
        }
    }
    return triangles;
}
