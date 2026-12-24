#include "CharacterContacts.h"

#include "BodyAsMet.h"
#include "PhysicsWorldImpl.h"

#include <algorithm>
#include <utility>

namespace
{
// Of the difference in speed, what one push takes away: the backend's own share for a body it pushes.
constexpr float kShareOfClosingSpeed = 0.9f;

JPH::Vec3 WithoutDownwardPart(JPH::Vec3Arg impulse, JPH::Vec3Arg up)
{
    return impulse - std::min(impulse.Dot(up), 0.0f) * up;
}
} // namespace

CharacterContacts::CharacterContacts(PhysicsWorldImpl& world)
    : World(world)
{
}

void CharacterContacts::ListenTo(JPH::CharacterVirtual& character)
{
    const bool hasAnswers = World.Images.Count() > 0 || World.Characters.Count() > 1 || !World.Followed.empty();
    character.SetListener(hasAnswers ? this : nullptr);
}

void CharacterContacts::EndMove(const JPH::CharacterVirtual& character, JPH::Vec3Arg gravity)
{
    const float dt = std::exchange(StepSeconds, 0.0f);
    const JPH::BodyID ground = character.GetGroundBodyID();
    if (World.Images.SourceOf(FromJph(ground)) == nullptr || dt <= 0.0f)
        return;
    const float shareOnGround = -character.GetGroundNormal().Dot(gravity.NormalizedOr(JPH::Vec3::sZero()));
    if (shareOnGround > 0.0f)
        BodyAsMet(World, ground).ApplyImpulse(character.GetMass() * shareOnGround * dt * gravity,
                                              character.GetGroundPosition());
}

bool CharacterContacts::IsFollowedBesideFeet(const JPH::CharacterVirtual& character, PhysicsBodyId met) const
{
    const bool isUnderFeet = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround
        && FromJph(character.GetGroundBodyID()) == met;
    return !isUnderFeet && World.Followed.contains(World.Images.RealBody(met));
}

void CharacterContacts::OnAdjustBodyVelocity(const JPH::CharacterVirtual* character, const JPH::Body& body,
                                             JPH::Vec3& linear, JPH::Vec3& angular)
{
    const PhysicsBodyId id = FromJph(body.GetID());
    if (IsFollowedBesideFeet(*character, id))
    {
        linear = JPH::Vec3::sZero();
        angular = JPH::Vec3::sZero();
    }
    else if (World.Images.SourceOf(id) != nullptr)
    {
        const BodyAsMet met(World, body.GetID());
        linear = met.LinearVelocity();
        angular = met.AngularVelocity();
    }
    else if (World.Characters.HasUnderFeet(*character, id))
    {
        linear = ToJph(World.Characters.VelocityOf(id));
    }
}

void CharacterContacts::OnContactAdded(const JPH::CharacterVirtual* character, const JPH::BodyID& body,
                                       const JPH::SubShapeID&, JPH::RVec3Arg point, JPH::Vec3Arg normal,
                                       JPH::CharacterContactSettings&)
{
    Push(*character, body, point, normal);
}

void CharacterContacts::OnContactPersisted(const JPH::CharacterVirtual* character, const JPH::BodyID& body,
                                           const JPH::SubShapeID&, JPH::RVec3Arg point, JPH::Vec3Arg normal,
                                           JPH::CharacterContactSettings&)
{
    Push(*character, body, point, normal);
}

void CharacterContacts::Push(const JPH::CharacterVirtual& character, const JPH::BodyID& body, JPH::RVec3Arg point,
                             JPH::Vec3Arg normal)
{
    if (World.Images.SourceOf(FromJph(body)) == nullptr || StepSeconds <= 0.0f)
        return;
    BodyAsMet met(World, body);
    const float closing = (character.GetLinearVelocity() - met.VelocityAt(point)).Dot(normal);
    const float inverseMass = met.InverseMassAt(point, normal);
    if (closing <= 0.0f || inverseMass <= 0.0f)
        return;
    const float impulse =
        std::min(kShareOfClosingSpeed * closing / inverseMass, character.GetMaxStrength() * StepSeconds);
    met.ApplyImpulse(WithoutDownwardPart(impulse * normal, character.GetUp()), point);
}
