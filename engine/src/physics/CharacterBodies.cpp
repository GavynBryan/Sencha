#include "CharacterBodies.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>

#include <algorithm>

namespace
{
float HalfSegmentOf(const JPH::CharacterVirtual& character)
{
    JPH_ASSERT(character.GetShape()->GetSubType() == JPH::EShapeSubType::Capsule);
    return static_cast<const JPH::CapsuleShape*>(character.GetShape())->GetHalfHeightOfCylinder();
}
} // namespace

void CharacterBodies::Add(PhysicsBodyId body, const JPH::CharacterVirtual& character)
{
    Characters.insert_or_assign(body, Entry{ .Character = &character });
}

void CharacterBodies::NoteMove(PhysicsBodyId body, const Vec3d& velocity)
{
    const auto found = Characters.find(body);
    if (found == Characters.end())
        return;
    found->second.Velocity = velocity;
    found->second.MovedAt = StepCount;
}

void CharacterBodies::SetAside(PhysicsBodyId body, bool aside)
{
    if (const auto found = Characters.find(body); found != Characters.end())
        found->second.Aside = aside;
}

bool CharacterBodies::GoesThrough(PhysicsBodyId mover, PhysicsBodyId other) const
{
    const Entry* const entry = Find(other);
    if (entry == nullptr)
        return false;
    // The backend names a ground for one that only leans on something too.
    const bool standsOnMover = HasMovedLately(*entry)
        && entry->Character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround
        && FromJph(entry->Character->GetGroundBodyID()) == mover;
    return entry->Aside || standsOnMover;
}

bool CharacterBodies::HasUnderFeet(const JPH::CharacterVirtual& character, PhysicsBodyId ground) const
{
    const Entry* const entry = Find(ground);
    if (entry == nullptr)
        return false;
    const JPH::CharacterVirtual& other = *entry->Character;
    const JPH::RVec3 lowerCapCentre = character.GetPosition() - character.GetUp() * HalfSegmentOf(character);
    const float reach = HalfSegmentOf(other);
    const float along = std::clamp(JPH::Vec3(lowerCapCentre - other.GetPosition()).Dot(other.GetUp()), -reach, reach);
    const JPH::Vec3 fromOther(lowerCapCentre - (other.GetPosition() + other.GetUp() * along));
    return !fromOther.IsNearZero() && fromOther.Dot(character.GetUp()) > 0.0f
        && !character.IsSlopeTooSteep(fromOther.Normalized());
}

Vec3d CharacterBodies::VelocityOf(PhysicsBodyId body) const
{
    const Entry* const entry = Find(body);
    return entry != nullptr && HasMovedLately(*entry) ? entry->Velocity : Vec3d::Zero();
}

const CharacterBodies::Entry* CharacterBodies::Find(PhysicsBodyId body) const
{
    const auto found = Characters.find(body);
    return found != Characters.end() ? &found->second : nullptr;
}
