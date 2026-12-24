#include <physics/BodyPrimitives.h>

#include "BodyPairFilters.h"
#include "PhysicsLayers.h"
#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

#include <physics/PhysicsWorld.h>

#include <optional>

namespace
{
class NoCopies final : public JPH::ObjectLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override
    {
        return layer != PhysicsObjectLayers::LocalCollision && layer != PhysicsObjectLayers::LinkImage
            && layer != PhysicsObjectLayers::CharacterImage;
    }
};

std::optional<CollisionShape> PrimitiveOf(const JPH::Shape& shape)
{
    switch (shape.GetSubType())
    {
    case JPH::EShapeSubType::Sphere:
        return CollisionShape::MakeSphere(static_cast<const JPH::SphereShape&>(shape).GetRadius());
    case JPH::EShapeSubType::Box:
        return CollisionShape::MakeBox(FromJph(static_cast<const JPH::BoxShape&>(shape).GetHalfExtent()));
    case JPH::EShapeSubType::Capsule:
    {
        const auto& capsule = static_cast<const JPH::CapsuleShape&>(shape);
        return CollisionShape::MakeCapsule(capsule.GetRadius(), capsule.GetHalfHeightOfCylinder());
    }
    default: return std::nullopt;
    }
}

BodyMotion MotionOf(const JPH::Body& body)
{
    if (body.IsStatic())
        return BodyMotion::Static;
    return body.IsKinematic() ? BodyMotion::Kinematic : BodyMotion::Dynamic;
}

BodyPrimitiveRole RoleOf(const JPH::Body& body)
{
    if (body.IsSensor())
        return BodyPrimitiveRole::Sensor;
    const JPH::ObjectLayer layer = body.GetObjectLayer();
    const bool isCharacter = layer == PhysicsObjectLayers::Character || layer == PhysicsObjectLayers::CharacterBody;
    return isCharacter ? BodyPrimitiveRole::Character : BodyPrimitiveRole::Solid;
}
} // namespace

void CollectBodyPrimitives(const PhysicsWorld& world, const Aabb3d& box, std::vector<BodyPrimitive>& out)
{
    const JPH::PhysicsSystem& system = world.Internal().System;
    JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> found;
    system.GetNarrowPhaseQuery().CollectTransformedShapes(ToJph(box), found, {}, NoCopies{});
    for (const JPH::TransformedShape& placed : found.mHits)
    {
        std::optional<CollisionShape> shape = PrimitiveOf(*placed.mShape);
        const JPH::BodyLockRead lock(system.GetBodyLockInterface(), placed.mBodyID);
        if (!shape || !lock.Succeeded())
            continue;
        const JPH::Body& body = lock.GetBody();
        *shape = ScaledCollisionShape(*shape, FromJph(placed.GetShapeScale()));
        const JPH::RMat44 at = placed.GetCenterOfMassTransform();
        shape->Center = FromJphR(at.GetTranslation());
        shape->Orientation = FromJph(at.GetQuaternion());
        out.push_back({ .Shape = *shape,
                        .Body = FromJph(placed.mBodyID),
                        .Motion = MotionOf(body),
                        .Role = RoleOf(body),
                        .Asleep = body.IsDynamic() && !body.IsActive(),
                        .Collision = CollisionOf(body.GetCollisionGroup()) });
    }
}
