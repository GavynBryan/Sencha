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
#include <span>
#include <vector>

namespace
{
// Below this a direction is held by rounding alone.
constexpr float kHeldTolerance = 1.0e-4f;
// Metres a second: what rests against a character comes at it no faster, and by rounding alone.
constexpr float kLeastBlow = 1.0e-3f;
// Two directions are against each other from here on: 120 degrees apart.
constexpr float kOpposed = -0.5f;

// A moving body the character touches, or that could reach it in this move.
struct NearBody
{
    BodyAsMet Body;
    JPH::SubShapeID Part;
    JPH::RVec3 Point;           // on the body, in the middle of where the two meet
    JPH::Vec3 TowardsCharacter; // unit length, square to where they meet
    float Gap = 0.0f;           // below zero they overlap
};

// The hit names any one point of an edge or a face that meets the character flat, which would spin the body.
JPH::Vec3 MiddleOfContact(const JPH::CollideShapeResult& hit, float farthestApart)
{
    JPH::ContactPoints onCharacter;
    JPH::ContactPoints onBody;
    JPH::ManifoldBetweenTwoFaces(hit.mContactPointOn1, hit.mContactPointOn2, hit.mPenetrationAxis, farthestApart,
                                 hit.mShape1Face, hit.mShape2Face, onCharacter,
                                 onBody JPH_IF_DEBUG_RENDERER(, JPH::RVec3::sZero()));
    JPH::Vec3 sum = JPH::Vec3::sZero();
    for (const JPH::Vec3& point : onBody)
        sum += point;
    return sum / static_cast<float>(onBody.size());
}

// Without sensors, and without what the character stands on, which carries it.
std::vector<NearBody> FindBodiesNear(PhysicsWorldImpl& world, const JPH::CharacterVirtual& character,
                                     const JPH::ObjectLayerFilter& layers, const JPH::BodyFilter& bodies)
{
    JPH::CollideShapeSettings settings;
    settings.mMaxSeparationDistance = character.GetCharacterPadding() + CharacterMover::ContactScanDistance;
    settings.mCollectFacesMode = JPH::ECollectFacesMode::CollectFaces;
    JPH::ClosestHitPerBodyCollisionCollector<JPH::CollideShapeCollector> found;
    const JPH::RVec3 origin = character.GetPosition(); // of the points it finds
    world.System.GetNarrowPhaseQuery().CollideShape(
        character.GetShape(), JPH::Vec3::sOne(), character.GetCenterOfMassTransform(), settings, origin, found,
        JPH::SpecifiedBroadPhaseLayerFilter(PhysicsBroadPhaseLayers::Moving), layers, bodies);
    // The broad phase finds them in no fixed order.
    std::ranges::sort(found.mHits, [](const JPH::CollideShapeResult& a, const JPH::CollideShapeResult& b) {
        return a.mBodyID2 < b.mBodyID2;
    });

    std::vector<NearBody> near;
    for (const JPH::CollideShapeResult& hit : found.mHits)
    {
        const BodyAsMet body(world, hit.mBodyID2);
        const bool carriesIt = character.IsSupported() && hit.mBodyID2 == character.GetGroundBodyID();
        const JPH::Vec3 towards = -hit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero());
        if (body.Real().IsSensor() || carriesIt || towards.IsNearZero())
            continue;
        near.push_back({ .Body = body,
                         .Part = hit.mSubShapeID2,
                         .Point = origin + MiddleOfContact(hit, settings.mMaxSeparationDistance),
                         .TowardsCharacter = towards,
                         .Gap = -hit.mPenetrationDepth - character.GetCharacterPadding() });
    }
    return near;
}

// The character while bodies strike it, one after another.
class StruckCharacter
{
public:
    StruckCharacter(PhysicsWorldImpl& world, const JPH::CharacterVirtual& character, JPH::Vec3Arg velocity,
                    std::span<const NearBody> near)
        : World(world)
        , Character(character)
        , Ground(character.IsSupported() ? character.GetGroundVelocity() : JPH::Vec3::sZero())
        , Near(near)
        , Wanted(velocity)
        , Walk(WithoutPartHeld(velocity - Ground))
    {
    }

    [[nodiscard]] JPH::Vec3 Velocity() const { return Wanted + Knock; }
    void TakeBlowFrom(const NearBody& near, float seconds);

private:
    [[nodiscard]] JPH::Vec3 WithoutPartHeld(JPH::Vec3Arg motion) const;
    [[nodiscard]] bool IsHeldBy(const JPH::CharacterVirtual::Contact& contact) const;
    [[nodiscard]] bool IsSqueezedAgainst(JPH::Vec3Arg towards) const;

    PhysicsWorldImpl& World;
    const JPH::CharacterVirtual& Character;
    JPH::Vec3 Ground; // the velocity of what it stands on
    std::span<const NearBody> Near;
    JPH::Vec3 Wanted;
    JPH::Vec3 Walk; // over what it stands on, as far as nothing holds it
    JPH::Vec3 Knock = JPH::Vec3::sZero(); // from the blows so far
};

void StruckCharacter::TakeBlowFrom(const NearBody& near, float seconds)
{
    BodyAsMet body = near.Body;
    const JPH::Vec3 towards = near.TowardsCharacter;
    const JPH::Vec3 bodyVelocity = body.VelocityAt(near.Point);
    const float closing = (bodyVelocity - (Ground + Walk + Knock)).Dot(towards);
    // What the character walks into is a push, which its move makes within its strength. Only the rest is a blow.
    const float walksIntoIt = std::max(-Walk.Dot(towards), 0.0f);
    const float speed = closing - walksIntoIt;
    // The move finds bodies where they stand now, so its ground may take the character into one that is on its way off.
    const float carriedIntoIt = std::max(-Ground.Dot(towards), 0.0f) * seconds;
    if (!body.Real().IsDynamic() || speed < kLeastBlow || std::max(closing * seconds, carriedIntoIt) < near.Gap)
        return;

    // As two objects of their masses, without bounce. One that is held gives way only along what holds it.
    const JPH::Vec3 givesWay = WithoutPartHeld(towards);
    const float characterInverseMass = std::max(givesWay.Dot(towards), 0.0f) / Character.GetMass();
    const float bodyInverseMass = body.InverseMassAt(near.Point, towards);
    const float impulse = speed / (characterInverseMass + bodyInverseMass);
    body.ApplyImpulse(-impulse * towards, near.Point);
    Knock += impulse / Character.GetMass() * givesWay;

    // The move takes the character out of it by the rest, unless another body is in the way.
    // The body goes no farther back than it came in the last step, where nothing was in its way, and than the
    // character's ground takes it.
    const float cameThisFar = std::max(bodyVelocity.Dot(towards), 0.0f) * World.LastStepSeconds;
    const float overlap = std::min(-near.Gap, cameThisFar) + carriedIntoIt;
    const float partMovedBack =
        IsSqueezedAgainst(towards) ? 1.0f : bodyInverseMass / (characterInverseMass + bodyInverseMass);
    if (overlap > 0.0f)
        body.MoveBy(-overlap * partMovedBack * towards);

    World.CharacterBlows.push_back({ .Character = UnpackEntity(Character.GetUserData()),
                                     .Body = SourceOfHit(World, body.Real(), near.Part).Entity,
                                     .Point = FromJphR(near.Point),
                                     .Impulse = FromJph(impulse * towards) });
}

// `motion` less the part of it into what holds the character. None where turning from one runs it into another, as
// in a wide corner.
JPH::Vec3 StruckCharacter::WithoutPartHeld(JPH::Vec3Arg motion) const
{
    JPH::Vec3 free = motion;
    for (const JPH::CharacterVirtual::Contact& contact : Character.GetActiveContacts())
        if (IsHeldBy(contact))
            free -= std::min(free.Dot(contact.mContactNormal), 0.0f) * contact.mContactNormal;
    const bool runsIntoAnother =
        std::ranges::any_of(Character.GetActiveContacts(), [&](const JPH::CharacterVirtual::Contact& contact) {
            return IsHeldBy(contact) && free.Dot(contact.mContactNormal) < -kHeldTolerance * motion.Length();
        });
    return runsIntoAnother ? JPH::Vec3::sZero() : free;
}

// By what no blow moves: the ground under it, a wall behind it.
bool StruckCharacter::IsHeldBy(const JPH::CharacterVirtual::Contact& contact) const
{
    const JPH::Body* const body = BodyOf(World, World.Images.RealBody(FromJph(contact.mBodyB)));
    return contact.mHadCollision && !contact.mWasDiscarded && !contact.mIsSensorB && body != nullptr
        && !body->IsDynamic();
}

// Whether a body on the other side is in the way of a character that is moved `towards` it.
bool StruckCharacter::IsSqueezedAgainst(JPH::Vec3Arg towards) const
{
    return std::ranges::any_of(Near, [&](const NearBody& other) {
        return other.Gap <= 0.0f && other.TowardsCharacter.Dot(towards) < kOpposed;
    });
}
} // namespace

JPH::Vec3 TakeBlows(PhysicsWorldImpl& world, const JPH::CharacterVirtual& character, JPH::Vec3Arg velocity,
                    float seconds, const JPH::ObjectLayerFilter& layers, const JPH::BodyFilter& bodies)
{
    if (seconds <= 0.0f || character.GetMass() <= 0.0f
        || world.System.GetNumActiveBodies(JPH::EBodyType::RigidBody) == 0)
        return velocity;
    const std::vector<NearBody> near = FindBodiesNear(world, character, layers, bodies);
    StruckCharacter struck(world, character, velocity, near);
    for (const NearBody& body : near)
        struck.TakeBlowFrom(body, seconds);
    return struck.Velocity();
}
