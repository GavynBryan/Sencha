#pragma once

#include <assets/static_mesh/StaticMeshVertex.h>
#include <math/Angle.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/2d/Rect2d.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <span>
#include <vector>

class MeshTriangles;

// Triangles a decal may lie on, in the space of the thing they belong to.
struct DecalSurface
{
    std::span<const StaticMeshVertex> Vertices;
    std::span<const std::uint32_t> Indices; // three per triangle
    Transform3f ToWorld = Transform3f::Identity();
};

// The box in the world whose picture is pressed onto the surfaces inside it. Rotation takes X to the
// picture's right, Y to its top, and Z out of the surface toward whoever looks at it.
struct DecalBox
{
    Vec3d Center = Vec3d::Zero();
    Quatf Rotation = Quatf::Identity();
    // Metres: the picture's width and height, then how deep the box reaches.
    Vec3d Size = Vec3d::One();
    // Radians between the box's Z and a surface's normal, past which the surface takes no decal.
    float LargestFacingAngle = ToRadians(60.0f);
    // The part of the texture that holds the picture, in texture coordinates.
    Rect2d Picture{ 0.0f, 0.0f, 1.0f, 1.0f };

    friend bool operator==(const DecalBox&, const DecalBox&) = default;
};

// The box's bounds in the space of a surface that stands at `surfaceToWorld`. A triangle whose own bounds do
// not meet them takes nothing from the box.
[[nodiscard]] Aabb3d BoundsInSurfaceSpace(const DecalBox& box, const Transform3f& surfaceToWorld);

struct DecalGeometry
{
    std::vector<StaticMeshVertex> Vertices;
    std::vector<std::uint32_t> Indices;
    Aabb3d Bounds = Aabb3d::Empty();
};

// The parts of the surface's triangles inside the box, in the surface's own space, where they lie
// exactly on it. They keep its normals and lightmap coordinates, and take the picture's texture
// coordinates and tangents. A face edge-on to the box or turned away from it is left out, whatever the
// largest facing angle.
[[nodiscard]] DecalGeometry ClipToDecalBox(const DecalSurface& surface, const DecalBox& box);

// ClipToDecalBox of those triangles of a mesh standing at `toWorld` that are near the box and in `sections`, a bit
// for each section.
[[nodiscard]] DecalGeometry ClipMeshToDecalBox(const MeshTriangles& mesh, std::uint32_t sections,
                                               const Transform3f& toWorld, const DecalBox& box);
