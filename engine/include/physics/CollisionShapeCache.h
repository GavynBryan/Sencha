#pragma once

#include <cstddef>
#include <memory>
#include <cstdint>
#include <span>

#include <math/Vec.h>
#include <physics/CollisionShape.h>

struct CollisionShapeCacheImpl;

//=============================================================================
// CollisionShapeCache
//
// Owns the collision mesh shapes (Jolt mesh shapes) behind a PIMPL, keyed by an
// engine-typed CollisionShapeHandle: cooked ones the collision-shape asset loader
// fills it with, and ones built at run time. PhysicsWorld::AddBody resolves a
// body's handle through it when creating a static body. Backend-free in this
// header, so Collider and the loader registration stay Jolt-free.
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

    // Restore a shape from a pre-baked blob (the cooked path). Returns an invalid
    // handle if the blob is malformed.
    [[nodiscard]] CollisionShapeHandle LoadBlob(std::span<const std::byte> blob);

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

    struct Part
    {
        CollisionShapeHandle Shape{};
        Vec3d                Position = Vec3d::Zero();
    };
    // Several shapes as one, each at its position: a body made from it is one
    // surface to what moves across it. The parts stay the caller's to release.
    [[nodiscard]] CollisionShapeHandle Join(std::span<const Part> parts);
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
    std::unique_ptr<CollisionShapeCacheImpl> Impl;
};
