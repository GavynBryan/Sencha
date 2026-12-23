#include "CharacterBlows.h"

#include "BodyAsMet.h"
#include "HitSource.h"
#include "PhysicsWorldImpl.h"

#include <physics/CharacterMover.h>
#include <physics/RigidBodyBinding.h>

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ManifoldBetweenTwoFaces.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>

#include <algorithm>
#include <utility>

namespace
{
using BodyHits = JPH::Array<JPH::CollideShapeResult>;

// The deepest or nearest point of each moving body the character touches or could be reached by, from its own position.
BodyHits FindBodiesNear(const PhysicsWorldImpl& world, const JPH::CharacterVirtual& character,
                        const JPH::ObjectLayerFilter& layers, const JPH::BodyFilter& bodies)
{
    JPH::CollideShapeSettings settings;
    settings.mMaxSeparationDistance = character.GetCharacterPadding() + CharacterMover::ContactScanDistance;
    settings.mCollectFacesMode = JPH::ECollectFacesMode::CollectFaces;
    JPH::ClosestHitPerBodyCollisionCollector<JPH::CollideShapeCollector> hits;
    world.System.GetNarrowPhaseQuery().CollideShape(
        character.GetShape(), JPH::Vec3::sOne(), character.GetCenterOfMassTransform(), settings,
        character.GetPosition(), hits, JPH::SpecifiedBroadPhaseLayerFilter(PhysicsBroadPhaseLayers::Moving), layers, bodies);
    // The broad phase finds them in no fixed order.
    std::ranges::sort(hits.mHits, [](const JPH::CollideShapeResult& a, const JPH::CollideShapeResult& b) {
        return a.mBodyID2 < b.mBodyID2;
    });
    return std::move(hits.mHits);
}

// On the body. The hit names any one point of an edge or a face that meets the character flat, which would spin it.
JPH::Vec3 MiddleOfContact(const JPH::CollideShapeResult& hit)
{
    JPH::ContactPoints onCharacter;
    JPH::ContactPoints onBody;
    JPH::ManifoldBetweenTwoFaces(hit.mContactPointOn1, hit.mContactPointOn2, hit.mPenetrationAxis,
                                 CharacterMover::ContactScanDistance, hit.mShape1Face, hit.mShape2Face, onCharacter,
                                 onBody JPH_IF_DEBUG_RENDERER(, JPH::RVec3::sZero()));
    JPH::Vec3 sum = JPH::Vec3::sZero();
    for (const JPH::Vec3& point : onBody)
        sum += point;
    return sum / static_cast<float>(onBody.size());
}

// The character while bodies strike it, one after another.
class StruckCharacter
{
public:
    StruckCharacter(PhysicsWorldImpl& world, const JPH::CharacterVirtual& character, JPH::Vec3Arg velocity,
                    const BodyHits& near)
        : World(world)
        , Character(character)
        , Ground(character.IsSupported() ? character.GetGroundVelocity() : JPH::Vec3::sZero())
        , Near(near)
        , Wanted(velocity)
    {
    }

    [[nodiscard]] JPH::Vec3 LeftWith() const { return Wanted + Knock; }
    void MeetBody(const JPH::CollideShapeResult& hit, float seconds);

private:
    [[nodiscard]] float ClosingSpeed(JPH::Vec3Arg bodyVelocity, JPH::Vec3Arg into) const;
    [[nodiscard]] JPH::Vec3 WithoutPartHeld(JPH::Vec3Arg motion) const;
    [[nodiscard]] bool IsSqueezedAgainst(JPH::Vec3Arg into) const;
    [[nodiscard]] bool IsHeldBy(const JPH::CharacterVirtual::Contact& contact) const;
    void Report(const BodyAsMet& body, const JPH::SubShapeID& part, JPH::RVec3Arg point, JPH::Vec3Arg impulse);

    PhysicsWorldImpl& World;
    const JPH::CharacterVirtual& Character;
    JPH::Vec3 Ground; // the velocity of what it stands on
    const BodyHits& Near;
    JPH::Vec3 Wanted;
    JPH::Vec3 Knock = JPH::Vec3::sZero(); // from the bodies met so far
};

void StruckCharacter::MeetBody(const JPH::CollideShapeResult& hit, float seconds)
{
    BodyAsMet body(World, hit.mBodyID2);
    const JPH::Vec3 into = -hit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero());
    // What it can stand on carries it instead.
    if (!body.Real().IsDynamic() || body.Real().IsSensor() || !Character.IsSlopeTooSteep(into))
        return;

    const JPH::RVec3 point = Character.GetPosition() + MiddleOfContact(hit);
    const float closing = ClosingSpeed(body.VelocityAt(point), into);
    const float gap = -hit.mPenetrationDepth - Character.GetCharacterPadding();
    if (closing <= 0.0f || gap > closing * seconds)
        return;

    // As two objects of their masses, without bounce. One that is held gives way only along what holds it.
    const JPH::Vec3 givesWay = WithoutPartHeld(into);
    const float characterShare = givesWay.Dot(into) / Character.GetMass();
    const float bodyShare = body.InverseMassAt(point, into);
    const float impulse = closing / (characterShare + bodyShare);
    body.Push(-impulse * into, point);
    Knock += impulse / Character.GetMass() * givesWay;

    // The move takes the character out of it by its own share, unless another body is in the way.
    // The body goes no farther back than it came in this time, where nothing was in its way.
    const float overlap = std::min(-gap, closing * seconds);
    const float shareMovedBack = IsSqueezedAgainst(into) ? 1.0f : bodyShare / (characterShare + bodyShare);
    if (overlap > 0.0f)
        body.MoveBy(-overlap * shareMovedBack * into);

    Report(body, hit.mSubShapeID2, point, impulse * into);
}

// Only what the body brings: what the character walks into is a push, which its move makes. Both are measured from
// what it stands on, as a lift or a cart drives it into a body with more than its own strength. What another body
// knocked it to counts in full.
float StruckCharacter::ClosingSpeed(JPH::Vec3Arg bodyVelocity, JPH::Vec3Arg into) const
{
    const float brought = (bodyVelocity - Ground).Dot(into);
    const float retreat = WithoutPartHeld(Wanted - Ground).Dot(into);
    return brought - std::max(retreat, 0.0f) - Knock.Dot(into);
}

// `motion` less the part of it into what holds the character.
JPH::Vec3 StruckCharacter::WithoutPartHeld(JPH::Vec3Arg motion) const
{
    JPH::Vec3 free = motion;
    for (const JPH::CharacterVirtual::Contact& contact : Character.GetActiveContacts())
        if (IsHeldBy(contact))
            free -= std::min(free.Dot(contact.mContactNormal), 0.0f) * contact.mContactNormal;
    return free;
}

// Whether a body on the other side is in the way of one that is pushed along `into`.
bool StruckCharacter::IsSqueezedAgainst(JPH::Vec3Arg into) const
{
    return std::ranges::any_of(Near, [&](const JPH::CollideShapeResult& hit) {
        return hit.mPenetrationDepth + Character.GetCharacterPadding() > 0.0f && hit.mPenetrationAxis.Dot(into) > 0.0f;
    });
}

// By what no blow moves: the ground under it, a wall behind it.
bool StruckCharacter::IsHeldBy(const JPH::CharacterVirtual::Contact& contact) const
{
    return contact.mHadCollision && !contact.mWasDiscarded && !contact.mIsSensorB
        && BodyOf(World, FromJph(contact.mBodyB)) != nullptr
        && !BodyAsMet(World, contact.mBodyB).Real().IsDynamic();
}

void StruckCharacter::Report(const BodyAsMet& body, const JPH::SubShapeID& part, JPH::RVec3Arg point,
                             JPH::Vec3Arg impulse)
{
    World.CharacterBlows.push_back({ .Character = UnpackEntity(Character.GetUserData()),
                                     .Body = SourceOfHit(World, body.Real(), part).Entity,
                                     .Point = FromJphR(point),
                                     .Impulse = FromJph(impulse) });
}
} // namespace

JPH::Vec3 TakeBlows(PhysicsWorldImpl& world, const JPH::CharacterVirtual& character, JPH::Vec3Arg velocity,
                    float seconds, const JPH::ObjectLayerFilter& layers, const JPH::BodyFilter& bodies)
{
    if (seconds <= 0.0f || character.GetMass() <= 0.0f
        || world.System.GetNumActiveBodies(JPH::EBodyType::RigidBody) == 0)
        return velocity;
    const BodyHits near = FindBodiesNear(world, character, layers, bodies);
    StruckCharacter struck(world, character, velocity, near);
    for (const JPH::CollideShapeResult& hit : near)
        struck.MeetBody(hit, seconds);
    return struck.LeftWith();
}
