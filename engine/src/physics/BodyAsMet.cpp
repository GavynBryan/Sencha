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
    return TurnFromReal(Body.GetLinearVelocity());
}

JPH::Vec3 BodyAsMet::AngularVelocity() const
{
    return TurnFromReal(Body.GetAngularVelocity());
}

JPH::Vec3 BodyAsMet::VelocityAt(JPH::RVec3Arg point) const
{
    return TurnFromReal(Body.GetPointVelocity(PlaceOnReal(point)));
}

float BodyAsMet::InverseMassAt(JPH::RVec3Arg point, JPH::Vec3Arg direction) const
{
    const JPH::Vec3 torque =
        JPH::Vec3(PlaceOnReal(point) - Body.GetCenterOfMassPosition()).Cross(TurnToReal(direction));
    return InverseMass(Body) + SpinFrom(Body, torque).Dot(torque);
}

void BodyAsMet::Push(JPH::Vec3Arg impulse, JPH::RVec3Arg point)
{
    World.System.GetBodyInterface().AddImpulse(Body.GetID(), TurnToReal(impulse), PlaceOnReal(point));
}

void BodyAsMet::MoveBy(JPH::Vec3Arg offset)
{
    World.System.GetBodyInterface().SetPosition(Body.GetID(), Body.GetPosition() + TurnToReal(offset),
                                                JPH::EActivation::Activate);
    World.Images.UpdateOf(FromJph(Body.GetID()));
}

JPH::RVec3 BodyAsMet::PlaceOnReal(JPH::RVec3Arg point) const
{
    return ToJphR(ToReal.TransformPoint(FromJphR(point)));
}

JPH::Vec3 BodyAsMet::TurnToReal(JPH::Vec3Arg direction) const
{
    return ToJph(ToReal.Rotation) * direction;
}

JPH::Vec3 BodyAsMet::TurnFromReal(JPH::Vec3Arg direction) const
{
    return ToJph(ToReal.Rotation).Conjugated() * direction;
}
