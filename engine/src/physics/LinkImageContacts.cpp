#include "LinkImageContacts.h"

#include "PhysicsWorldImpl.h"

#include <math/geometry/3d/RigidMapping.h>

#include <algorithm>
#include <utility>

namespace
{
// Of the difference in speed, what one push takes away: the backend's own share for a body it pushes.
constexpr float kShareOfClosingSpeed = 0.9f;

float InverseMassAt(const JPH::Body& body, JPH::RVec3Arg point, JPH::Vec3Arg direction)
{
    const JPH::Vec3 torque = JPH::Vec3(point - body.GetCenterOfMassPosition()).Cross(direction);
    return InverseMass(body) + SpinFrom(body, torque).Dot(torque);
}

JPH::Vec3 WithoutDownwardPart(JPH::Vec3Arg impulse, JPH::Vec3Arg up)
{
    return impulse - std::min(impulse.Dot(up), 0.0f) * up;
}
} // namespace

LinkImageContacts::LinkImageContacts(PhysicsWorldImpl& world)
    : World(world)
{
}

void LinkImageContacts::ListenTo(JPH::CharacterVirtual& character)
{
    character.SetListener(World.Images.Count() > 0 ? this : nullptr);
}

void LinkImageContacts::EndMove(const JPH::CharacterVirtual& character, JPH::Vec3Arg gravity)
{
    const float dt = std::exchange(StepSeconds, 0.0f);
    const BodyInOpening* const ground = World.Images.SourceOf(FromJph(character.GetGroundBodyID()));
    if (ground == nullptr || dt <= 0.0f)
        return;
    const float shareOnGround = -character.GetGroundNormal().Dot(gravity.NormalizedOr(JPH::Vec3::sZero()));
    if (shareOnGround > 0.0f)
        ApplyThroughLink(*ground, character.GetMass() * shareOnGround * dt * gravity, character.GetGroundPosition());
}

void LinkImageContacts::OnAdjustBodyVelocity(const JPH::CharacterVirtual*, const JPH::Body& body, JPH::Vec3& linear,
                                             JPH::Vec3& angular)
{
    const BodyInOpening* const source = World.Images.SourceOf(FromJph(body.GetID()));
    if (source == nullptr)
        return;
    const JPH::Body& real = *BodyOf(World, source->Body);
    const JPH::Quat turn = ToJph(source->Exit.Mapping.Rotation);
    linear = turn * real.GetLinearVelocity();
    angular = turn * real.GetAngularVelocity();
}

void LinkImageContacts::OnContactAdded(const JPH::CharacterVirtual* character, const JPH::BodyID& body,
                                       const JPH::SubShapeID&, JPH::RVec3Arg point, JPH::Vec3Arg normal,
                                       JPH::CharacterContactSettings&)
{
    Push(*character, body, point, normal);
}

void LinkImageContacts::OnContactPersisted(const JPH::CharacterVirtual* character, const JPH::BodyID& body,
                                           const JPH::SubShapeID&, JPH::RVec3Arg point, JPH::Vec3Arg normal,
                                           JPH::CharacterContactSettings&)
{
    Push(*character, body, point, normal);
}

void LinkImageContacts::Push(const JPH::CharacterVirtual& character, const JPH::BodyID& body, JPH::RVec3Arg point,
                             JPH::Vec3Arg normal)
{
    const BodyInOpening* const source = World.Images.SourceOf(FromJph(body));
    if (source == nullptr || StepSeconds <= 0.0f)
        return;
    const JPH::Body& real = *BodyOf(World, source->Body);
    const Transform3f back = InverseRigidMapping(source->Exit.Mapping);
    const JPH::RVec3 pointOnReal = ToJphR(back.TransformPoint(FromJphR(point)));
    const JPH::Vec3 intoReal = ToJph(back.Rotation) * normal;
    const float closing =
        character.GetLinearVelocity().Dot(normal) - real.GetPointVelocity(pointOnReal).Dot(intoReal);
    const float inverseMass = InverseMassAt(real, pointOnReal, intoReal);
    if (closing <= 0.0f || inverseMass <= 0.0f)
        return;
    const float impulse =
        std::min(kShareOfClosingSpeed * closing / inverseMass, character.GetMaxStrength() * StepSeconds);
    ApplyThroughLink(*source, WithoutDownwardPart(impulse * normal, character.GetUp()), point);
}

void LinkImageContacts::ApplyThroughLink(const BodyInOpening& source, JPH::Vec3Arg impulse, JPH::RVec3Arg point)
{
    const Transform3f back = InverseRigidMapping(source.Exit.Mapping);
    World.System.GetBodyInterface().AddImpulse(ToJph(source.Body), ToJph(back.Rotation) * impulse,
                                               ToJphR(back.TransformPoint(FromJphR(point))));
}
