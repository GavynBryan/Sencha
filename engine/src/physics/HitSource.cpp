#include "HitSource.h"

#include "PhysicsWorldImpl.h"

#include <physics/RigidBodyBinding.h>

#include <Jolt/Physics/Collision/Shape/MeshShape.h>

#include <algorithm>

const TriangleSource* TriangleSourceOf(const PhysicsWorldImpl& world, JPH::BodyID body, const JPH::Shape& shape,
                                       const JPH::SubShapeID& part)
{
    if (world.TriangleSources.empty())
        return nullptr;
    const auto found = world.TriangleSources.find(body.GetIndexAndSequenceNumber());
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
        return *source;
    return TriangleSource{ .Entity = UnpackEntity(body.GetUserData()) };
}

bool IgnoresTriangle(const PhysicsWorldImpl& world, std::span<const EntityId> ignored, JPH::BodyID body,
                     const JPH::Shape& shape, const JPH::SubShapeID& part)
{
    if (ignored.empty())
        return false;
    const TriangleSource* source = TriangleSourceOf(world, body, shape, part);
    return source != nullptr && std::ranges::find(ignored, source->Entity) != ignored.end();
}
