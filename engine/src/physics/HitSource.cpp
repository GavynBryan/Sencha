#include "HitSource.h"

#include "PhysicsWorldImpl.h"
#include "SurfaceMaterial.h"

#include <physics/RigidBodyBinding.h>

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>

#include <algorithm>

const TriangleSource* TriangleSourceOf(const PhysicsWorldImpl& world, JPH::BodyID body, const JPH::Shape& shape,
                                       const JPH::SubShapeID& part)
{
    if (world.TriangleSources.empty())
        return nullptr;
    const auto found = world.TriangleSources.find(world.Images.RealBody(FromJph(body)).Value);
    if (found == world.TriangleSources.end())
        return nullptr;
    JPH::SubShapeID triangle;
    const JPH::Shape* leaf = shape.GetLeafShape(part, triangle);
    if (leaf == nullptr || leaf->GetSubType() != JPH::EShapeSubType::Mesh)
        return nullptr;
    const JPH::uint32 index = static_cast<const JPH::MeshShape*>(leaf)->GetTriangleUserData(triangle);
    return index < found->second.size() ? &found->second[index] : nullptr;
}

TriangleSource SourceOfHit(const PhysicsWorldImpl& world, const JPH::Body& body, const JPH::SubShapeID& part)
{
    if (const TriangleSource* source = TriangleSourceOf(world, body.GetID(), *body.GetShape(), part))
    {
        TriangleSource named = *source;
        if (!named.Surface.Kind.IsValid())
            named.Surface.Kind = SurfaceKindAt(world, body, part);
        return named;
    }
    return TriangleSource{ .Entity = UnpackEntity(body.GetUserData()),
                           .Surface = { .Kind = SurfaceKindAt(world, body, part) } };
}

TriangleSource SourceOfHit(const PhysicsWorldImpl& world, JPH::BodyID body, const JPH::SubShapeID& part)
{
    const JPH::BodyLockRead lock(world.System.GetBodyLockInterface(), body);
    return lock.Succeeded() ? SourceOfHit(world, lock.GetBody(), part) : TriangleSource{};
}

bool IsIgnored(std::span<const EntityId> ignored, EntityId entity)
{
    return entity.IsValid() && std::ranges::find(ignored, entity) != ignored.end();
}

bool IgnoresTriangle(const PhysicsWorldImpl& world, std::span<const EntityId> ignored, JPH::BodyID body,
                     const JPH::Shape& shape, const JPH::SubShapeID& part)
{
    if (ignored.empty())
        return false;
    const TriangleSource* source = TriangleSourceOf(world, body, shape, part);
    return source != nullptr && IsIgnored(ignored, source->Entity);
}
