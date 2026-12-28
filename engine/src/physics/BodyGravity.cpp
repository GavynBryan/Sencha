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
} // namespace

BodyGravity::BodyGravity(JPH::PhysicsSystem& system)
    : System(system)
{
}

void BodyGravity::Set(PhysicsBodyId body, float scale, const Vec3d& up)
{
    assert(std::abs(up.SqrMagnitude() - 1.0f) < 1.0e-3f && "a body's up has length one");
    JPH::BodyInterface& bodies = System.GetBodyInterface();
    const bool fallsTheWorldsWay =
        up == Vec3d::Up() || bodies.GetMotionType(ToJph(body)) != JPH::EMotionType::Dynamic;
    bodies.SetGravityFactor(ToJph(body), fallsTheWorldsWay ? scale : 0.0f);
    const auto place = std::ranges::lower_bound(FallingOwnWay, body.Value, {}, kById);
    const bool isHeld = place != FallingOwnWay.end() && place->Body == body;
    if (fallsTheWorldsWay && isHeld)
        FallingOwnWay.erase(place);
    else if (!fallsTheWorldsWay && isHeld)
        *place = { body, up, scale };
    else if (!fallsTheWorldsWay)
        FallingOwnWay.insert(place, { body, up, scale });
}

void BodyGravity::Forget(PhysicsBodyId body)
{
    std::erase_if(FallingOwnWay, [body](const OwnWay& own) { return own.Body == body; });
}

float BodyGravity::ScaleOf(PhysicsBodyId body) const
{
    const OwnWay* const own = Find(body);
    return own != nullptr ? own->Scale : System.GetBodyInterface().GetGravityFactor(ToJph(body));
}

Vec3d BodyGravity::UpOf(PhysicsBodyId body) const
{
    const OwnWay* const own = Find(body);
    return own != nullptr ? own->Up : Vec3d::Up();
}

JPH::Vec3 BodyGravity::VelocityFrom(const JPH::Body& body, float seconds) const
{
    if (!body.IsDynamic())
        return JPH::Vec3::sZero();
    if (const OwnWay* const own = Find(FromJph(body.GetID())))
        return -ToJph(own->Up) * StrengthOf(System.GetGravity()) * (own->Scale * seconds);
    return System.GetGravity() * (body.GetMotionProperties()->GetGravityFactor() * seconds);
}

void BodyGravity::PushOwnWay()
{
    for (const OwnWay& own : FallingOwnWay)
    {
        JPH::Body* const body = System.GetBodyLockInterfaceNoLock().TryGetBody(ToJph(own.Body));
        if (body != nullptr && body->IsActive())
            body->AddForce(AccelerationOf(*body) / body->GetMotionProperties()->GetInverseMass());
    }
}

const BodyGravity::OwnWay* BodyGravity::Find(PhysicsBodyId body) const
{
    const auto place = std::ranges::lower_bound(FallingOwnWay, body.Value, {}, kById);
    return place != FallingOwnWay.end() && place->Body == body ? &*place : nullptr;
}
