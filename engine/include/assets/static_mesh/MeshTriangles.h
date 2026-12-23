#pragma once

#include <assets/static_mesh/StaticMeshVertex.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>
#include <math/geometry/3d/Triangle3d.h>
#include <math/spatial/BoundsTree.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct MeshGeometry;

// Triangles copied out of a mesh, in its own space. Their vertices carry position, normal and lightmap
// coordinates; the texture coordinates and tangents are zero.
struct CopiedTriangles
{
    std::vector<StaticMeshVertex> Vertices;
    std::vector<std::uint32_t> Indices; // three per triangle
};

// Asks for the nearest point of a mesh's surface whose normal is close to a wanted one. All of it is in the world.
struct FacingPointQuery
{
    Vec3d From;
    Vec3d WantedNormal; // unit length
    float Reach = 0.0f; // metres; the point must be nearer than this
    // Radians the surface's normal may be from WantedNormal; for a decal, pass DecalBox::LargestFacingAngle. A
    // surface at a right angle or more never counts.
    float LargestFacingAngle = 0.0f;
};

struct FacingPoint
{
    Vec3d Position; // in the world
    Vec3d Normal;   // of the flat triangle, unit length
};

// The triangles a mesh draws, kept in main memory with a tree that finds the few near a place. Each placement
// of the mesh picks its materials, so which sections take decals differs between them: every question takes
// the sections to look at, a bit for each as in StaticMeshComponent::SectionMask.
class MeshTriangles
{
public:
    MeshTriangles() = default;
    // The geometry must have passed ValidateMeshGeometry.
    explicit MeshTriangles(const MeshGeometry& geometry);

    [[nodiscard]] bool Empty() const { return SectionOfTriangle.empty(); }
    [[nodiscard]] std::size_t Bytes() const;

    // Adds every triangle whose own bounds meet `bounds`, both in the mesh's space, by section and then in
    // the order the section draws them.
    void AppendMeeting(const Aabb3d& bounds, std::uint32_t sectionMask, CopiedTriangles& out) const;

    // Of two points equally near, either. Distances are true ones whatever the scale of `toWorld`.
    [[nodiscard]] std::optional<FacingPoint> NearestFacing(const FacingPointQuery& query, const Transform3f& toWorld,
                                                           std::uint32_t sectionMask) const;

private:
    // The part of a StaticMeshVertex a decal keeps.
    struct Vertex
    {
        Vec3d Position;
        Vec3d Normal;
        std::uint16_t LightmapU = 0;
        std::uint16_t LightmapV = 0;
    };

    [[nodiscard]] std::span<const std::uint32_t> IndicesOf(std::uint32_t triangle) const;
    [[nodiscard]] Triangle3d PositionsOf(std::uint32_t triangle) const;
    [[nodiscard]] bool IsInSections(std::uint32_t triangle, std::uint32_t sectionMask) const;

    std::vector<Vertex> Vertices;
    std::vector<std::uint32_t> Indices; // three per triangle
    std::vector<std::uint8_t> SectionOfTriangle;
    BoundsTree Tree;
};
