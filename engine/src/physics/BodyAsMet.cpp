#include "BodyAsMet.h"

#include "PhysicsWorldImpl.h"

#include <math/geometry/3d/RigidMapping.h>

namespace
{
Transform3f MappingToReal(const PhysicsWorldImpl& world, JPH::BodyID met)
{
    const BodyInOpening* const source = world.Images.SourceOf(FromJph(met));
    return source != nullptr ? InverseRigidMapping(source->Exit.Mapping) : Transform3f::Identity();
}
} // namespace

BodyAsMet::BodyAsMet(PhysicsWorldImpl& world, JPH::BodyID met)
    : World(world)
    , ToReal(MappingToReal(world, met))
    , Body(*BodyOf(world, world.Images.RealBody(FromJph(met))))
{
}

JPH::Vec3 BodyAsMet::LinearVelocity() const
{
    return FromRealDirection(Body.GetLinearVelocity());
}

JPH::Vec3 BodyAsMet::AngularVelocity() const
{
    return FromRealDirection(Body.GetAngularVelocity());
}

JPH::Vec3 BodyAsMet::VelocityAt(JPH::RVec3Arg point) const
{
    return FromRealDirection(Body.GetPointVelocity(ToRealPoint(point)));
}

JPH::Vec3 BodyAsMet::VelocityFromGravity(float seconds) const
{
    return FromRealDirection(::VelocityFromGravity(World.System, Body, seconds));
}

float BodyAsMet::InverseMassAt(JPH::RVec3Arg point, JPH::Vec3Arg direction) const
{
    const JPH::Vec3 torque =
        JPH::Vec3(ToRealPoint(point) - Body.GetCenterOfMassPosition()).Cross(ToRealDirection(direction));
    return InverseMass(Body) + SpinFrom(Body, torque).Dot(torque);
}

void BodyAsMet::ApplyImpulse(JPH::Vec3Arg impulse, JPH::RVec3Arg point)
{
    World.System.GetBodyInterface().AddImpulse(Body.GetID(), ToRealDirection(impulse), ToRealPoint(point));
}

void BodyAsMet::MoveBy(JPH::Vec3Arg offset)
{
    World.System.GetBodyInterface().SetPosition(Body.GetID(), Body.GetPosition() + ToRealDirection(offset),
                                                JPH::EActivation::Activate);
    World.Images.UpdateOf(FromJph(Body.GetID()));
}

JPH::RVec3 BodyAsMet::ToRealPoint(JPH::RVec3Arg point) const
{
    return ToJphR(ToReal.TransformPoint(FromJphR(point)));
}

JPH::Vec3 BodyAsMet::ToRealDirection(JPH::Vec3Arg direction) const
{
    return ToJph(ToReal.Rotation) * direction;
}

JPH::Vec3 BodyAsMet::FromRealDirection(JPH::Vec3Arg direction) const
{
    return ToJph(ToReal.Rotation).Conjugated() * direction;
}
