#pragma once

#include <cstddef>
#include <memory>
#include <cstdint>
#include <span>

#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <physics/CollisionShape.h>

struct CollisionShapeCacheImpl;

struct SourcedTriangles;
struct TriangleSource;

//=============================================================================
// CollisionShapeCache
//
// Owns the collision mesh shapes (Jolt mesh shapes) behind a PIMPL, keyed by an
// engine-typed CollisionShapeHandle: ones restored from a zone's cooked collision
// (physics/ZoneCollision.h), and ones built at run time. PhysicsWorld::AddBody resolves a
// body's handle through it when creating a static body. Backend-free in this
// header, so Collider stays Jolt-free.
//
// One cache shared across zones (collision shapes are content): held alongside
// the shared PhysicsWorld by PhysicsStepSystem.
//=============================================================================
class CollisionShapeCache
{
public:
    CollisionShapeCache();
    ~CollisionShapeCache();

    CollisionShapeCache(CollisionShapeCache&&) noexcept;
    CollisionShapeCache& operator=(CollisionShapeCache&&) noexcept;
    CollisionShapeCache(const CollisionShapeCache&) = delete;
    CollisionShapeCache& operator=(const CollisionShapeCache&) = delete;

    // Restore a shape from the bytes a .scol holds (physics/CollisionFile.h), or return an invalid
    // handle. `surfaceKinds` is what the surface indices it was baked with mean.
    [[nodiscard]] CollisionShapeHandle LoadBlob(std::span<const std::byte> blob,
                                                std::span<const GameplayTagId> surfaceKinds = {});

    enum class MeshBuildStatus : std::uint8_t
    {
        Built,
        // Every triangle was degenerate or repeated, or there were none: no shape, and no fault.
        NoTriangles,
        Failed,
    };

    struct MeshBuild
    {
        CollisionShapeHandle Shape{};
        MeshBuildStatus Status = MeshBuildStatus::Failed;
    };

    // The same kind of shape built at run time from three positions per
    // triangle, coincident corners welded. Each triangle keeps its index in
    // `triangles`, which BodyDesc::TriangleSources is read by.
    [[nodiscard]] MeshBuild BuildMesh(std::span<const Vec3d> triangles);
    // Of triangles that name their corners, three to each, and share those they have in common. Welds nothing.
    struct IndexedTriangles
    {
        std::span<const Vec3d> Points;
        std::span<const std::uint32_t> Indices;
    };
    [[nodiscard]] MeshBuild BuildMesh(const IndexedTriangles& triangles);
    // Each triangle has its source's surface, and not its body's.
    [[nodiscard]] MeshBuild BuildMesh(const SourcedTriangles& triangles);

    // Frees the handle for reuse; a body made from it keeps the shape until removed.
    void Release(CollisionShapeHandle handle);

    [[nodiscard]] bool Has(CollisionShapeHandle handle) const;
    // What the backend reports the shape occupies; zero for a handle that holds none.
    [[nodiscard]] std::size_t SizeBytes(CollisionShapeHandle handle) const;
    [[nodiscard]] std::size_t Count() const;

    // Backend access for PhysicsWorld (incomplete type here; usable only by
    // physics .cpp that include the internal header).
    [[nodiscard]] CollisionShapeCacheImpl& Internal() { return *Impl; }
    [[nodiscard]] const CollisionShapeCacheImpl& Internal() const { return *Impl; }

private:
    [[nodiscard]] MeshBuild BuildMesh(std::span<const Vec3d> triangles, std::span<const TriangleSource> sources);

    std::unique_ptr<CollisionShapeCacheImpl> Impl;
};
