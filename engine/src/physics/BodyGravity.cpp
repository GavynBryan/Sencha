#include "BodyGravity.h"

#include "PhysicsWorldImpl.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace
{
constexpr auto kById = [](const auto& entry) { return entry.Body.Value; };

// The World pulls along +Y or against it (WorldGravityOf), and one whose strength is below zero pulls up.
float StrengthOf(JPH::Vec3Arg worldGravity)
{
    return worldGravity.GetY() > 0.0f ? -worldGravity.Length() : worldGravity.Length();
}

// Of the points they meet at. The normal is from the first to the second.
float FastestClosing(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold)
{
    float fastest = 0.0f;
    for (JPH::uint point = 0; point < manifold.mRelativeContactPointsOn1.size(); ++point)
    {
        const JPH::RVec3 at = manifold.GetWorldSpaceContactPointOn1(point);
        const JPH::Vec3 closing = body1.GetPointVelocity(at) - body2.GetPointVelocity(at);
        fastest = std::max(fastest, closing.Dot(manifold.mWorldSpaceNormal));
    }
    return fastest;
}
} // namespace

BodyGravity::BodyGravity(JPH::PhysicsSystem& system)
    : System(system)
{
}

void BodyGravity::Set(PhysicsBodyId body, float scale, const Vec3d& up)
{
    assert(std::abs(up.SqrMagnitude() - 1.0f) < 1.0e-3f && "a body's up has length one");
    JPH::BodyInterface& bodies = System.GetBodyInterface();
    const bool isLeftToBackend =
        up == Vec3d::Up() || bodies.GetMotionType(ToJph(body)) != JPH::EMotionType::Dynamic;
    bodies.SetGravityFactor(ToJph(body), isLeftToBackend ? scale : 0.0f);
    const auto place = std::ranges::lower_bound(WithOwnUp, body.Value, {}, kById);
    const bool isHeld = place != WithOwnUp.end() && place->Body == body;
    if (isLeftToBackend && isHeld)
        WithOwnUp.erase(place);
    else if (!isLeftToBackend && isHeld)
        *place = { body, up, scale };
    else if (!isLeftToBackend)
        WithOwnUp.insert(place, { body, up, scale });
}

void BodyGravity::Forget(PhysicsBodyId body)
{
    std::erase_if(WithOwnUp, [body](const OwnUp& own) { return own.Body == body; });
}

float BodyGravity::ScaleOf(PhysicsBodyId body) const
{
    const OwnUp* const own = Find(body);
    return own != nullptr ? own->Scale : System.GetBodyInterface().GetGravityFactor(ToJph(body));
}

Vec3d BodyGravity::UpOf(PhysicsBodyId body) const
{
    const OwnUp* const own = Find(body);
    return own != nullptr ? own->Up : Vec3d::Up();
}

JPH::Vec3 BodyGravity::VelocityFrom(const JPH::Body& body, float seconds) const
{
    if (!body.IsDynamic())
        return JPH::Vec3::sZero();
    if (const OwnUp* const own = Find(FromJph(body.GetID())))
        return -ToJph(own->Up) * StrengthOf(System.GetGravity()) * (own->Scale * seconds);
    return System.GetGravity() * (body.GetMotionProperties()->GetGravityFactor() * seconds);
}

// A bounce gives back the speed a body came with, without what gravity added in the step it hits. The backend leaves out
// its own gravity but not the push, so a ball that bounces well would never come to rest.
float BodyGravity::RestitutionOf(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                                 float restitution, float stepSeconds) const
{
    const bool hasOwnUp1 = Find(FromJph(body1.GetID())) != nullptr;
    const bool hasOwnUp2 = Find(FromJph(body2.GetID())) != nullptr;
    if (!hasOwnUp1 && !hasOwnUp2)
        return restitution;
    const float added1 = VelocityFrom(body1, stepSeconds).Dot(manifold.mWorldSpaceNormal);
    const float added2 = -VelocityFrom(body2, stepSeconds).Dot(manifold.mWorldSpaceNormal);
    const float addedByPush = (hasOwnUp1 ? added1 : 0.0f) + (hasOwnUp2 ? added2 : 0.0f);
    const float addedByBackend = added1 + added2 - addedByPush;
    const float bouncedByBackend = FastestClosing(body1, body2, manifold) - addedByBackend;
    if (bouncedByBackend <= 0.0f)
        return restitution;
    return restitution * std::max(bouncedByBackend - addedByPush, 0.0f) / bouncedByBackend;
}

void BodyGravity::PushThoseWithOwnUp()
{
    for (const OwnUp& own : WithOwnUp)
    {
        JPH::Body* const body = System.GetBodyLockInterfaceNoLock().TryGetBody(ToJph(own.Body));
        if (body != nullptr && body->IsActive())
            body->AddForce(AccelerationOf(*body) / body->GetMotionProperties()->GetInverseMass());
    }
}

const BodyGravity::OwnUp* BodyGravity::Find(PhysicsBodyId body) const
{
    const auto place = std::ranges::lower_bound(WithOwnUp, body.Value, {}, kById);
    return place != WithOwnUp.end() && place->Body == body ? &*place : nullptr;
}
