#include <physics/CharacterMover.h>

#include "HitSource.h"
#include "PhysicsWorldImpl.h"
#include "SensorShapeQuery.h"
#include "StaticCollisionFilter.h"

#include <algorithm>

#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>

#include <math/Angle.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

namespace
{
constexpr float kMinimumAxisLengthSquared = 1.0e-8f;

Vec3d SafeUpAxis(const Vec3d& candidate)
{
    if (candidate.SqrMagnitude() <= kMinimumAxisLengthSquared)
        return Vec3d(0.0f, 1.0f, 0.0f);
    return candidate.Normalized();
}

CharacterSupportKind ClassifySupport(const JPH::CharacterVirtual& character)
{
    switch (character.GetGroundState())
    {
    case JPH::CharacterBase::EGroundState::OnGround:
        return CharacterSupportKind::Stable;
    case JPH::CharacterBase::EGroundState::OnSteepGround:
    case JPH::CharacterBase::EGroundState::NotSupported:
        return CharacterSupportKind::Steep;
    case JPH::CharacterBase::EGroundState::InAir:
        break;
    }
    return CharacterSupportKind::None;
}

// The ground body carries its owning entity in its user data, the same packing
// the rigid-body binding writes; a local collision set names it per triangle.
EntityId ResolveGroundEntity(const PhysicsWorldImpl& scene, const JPH::CharacterVirtual& character)
{
    const JPH::BodyID body = character.GetGroundBodyID();
    if (body.IsInvalid())
        return {};

    const JPH::BodyLockRead lock(scene.System.GetBodyLockInterface(), body);
    if (!lock.Succeeded())
        return {};

    return SourceOfHit(scene, lock.GetBody(), character.GetGroundSubShapeID()).Entity;
}
} // namespace

struct CharacterMoverImpl
{
    PhysicsWorldImpl* Scene = nullptr;
    JPH::Ref<JPH::CharacterVirtual> Character;
    float StepHeight = 0.35f;
    float GroundSnapDistance = 0.25f;
    Vec3d SensorPosition{};
    CollisionFilter Collision;
};

CharacterMover::CharacterMover(PhysicsWorld& world, const CharacterMoverConfig& config, const Vec3d& position)
    : Impl(std::make_unique<CharacterMoverImpl>())
{
    Impl->Scene = &world.Internal();
    Impl->StepHeight = std::max(0.0f, config.StepHeight);
    Impl->GroundSnapDistance = std::max(0.0f, config.GroundSnapDistance);
    Impl->SensorPosition = position;
    Impl->Collision = config.Collision;

    const float radius = config.Radius;
    const float cylinderHalfHeight = std::max(0.0f, config.Height * 0.5f - radius);

    JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
    settings->mShape = new JPH::CapsuleShape(cylinderHalfHeight, radius); // centered: position is capsule center
    settings->mInnerBodyShape = settings->mShape;
    settings->mInnerBodyLayer = PhysicsObjectLayers::CharacterBody;
    settings->mMaxSlopeAngle = ToRadians(config.SlopeLimitDegrees);
    settings->mMass = config.Mass;
    settings->mUp = JPH::Vec3::sAxisY();
    settings->mCharacterPadding = std::max(0.0f, config.SkinWidth);
    settings->mPredictiveContactDistance = ContactScanDistance;
    // Keep the character out of geometry by its own margin, like a body skin.
    settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -radius);

    Impl->Character = new JPH::CharacterVirtual(settings, ToJphR(position), JPH::Quat::sIdentity(),
                                                PackEntity(config.Owner), &Impl->Scene->System);
    if (Impl->Character->GetInnerBodyID().IsInvalid())
        ++Impl->Scene->CapacityFailures.BodiesRefused;
    else
        Impl->Scene->System.GetBodyInterface().SetCollisionGroup(Impl->Character->GetInnerBodyID(),
                                                                 GroupOf(config.Collision));
}

CharacterMover::~CharacterMover() = default;
CharacterMover::CharacterMover(CharacterMover&&) noexcept = default;
CharacterMover& CharacterMover::operator=(CharacterMover&&) noexcept = default;

CharacterMoveResult CharacterMover::Move(const CharacterMoveRequest& request)
{
    JPH::CharacterVirtual& character = *Impl->Character;

    const Vec3d up = SafeUpAxis(request.UpAxis);

    // Gravity reaches the backend as a direction for its stair and floor-stick
    // passes only. Integrating it is locomotion's job: doing it here as well
    // would apply it twice, and the request that arrives is already the full
    // composed velocity.
    const Vec3d gravity = request.Gravity * request.GravityScale;

    character.SetLinearVelocity(ToJph(request.Velocity));
    character.SetUp(ToJph(up));

    JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
    updateSettings.mWalkStairsStepUp = ToJph(up * Impl->StepHeight);
    if (request.AllowGroundSnap)
    {
        updateSettings.mStickToFloorStepDown = ToJph(up * -Impl->GroundSnapDistance);
    }
    else
    {
        updateSettings.mStickToFloorStepDown = JPH::Vec3::sZero();
    }

    const JPH::PhysicsSystem& system = Impl->Scene->System;
    const JPH::DefaultObjectLayerFilter characterLayers = system.GetDefaultLayerFilter(PhysicsObjectLayers::Character);
    character.ExtendedUpdate(
        request.DeltaSeconds,
        ToJph(gravity),
        updateSettings,
        system.GetDefaultBroadPhaseLayerFilter(PhysicsObjectLayers::Character),
        StaticCollisionLayerFilter(characterLayers, request.StaticCollision),
        MetBodyFilter(request.StaticCollision, Impl->Collision),
        {},
        Impl->Scene->Temp);

    CharacterMoveResult result;
    result.Position = FromJphR(character.GetPosition());
    // The achieved velocity, not the requested one: sliding off a slope or
    // hitting a ceiling is exactly what the caller needs to see.
    result.Velocity = FromJph(character.GetLinearVelocity());

    result.Support.Kind = ClassifySupport(character);
    if (result.Support.Kind != CharacterSupportKind::None)
    {
        result.Support.Surface = ResolveGroundEntity(*Impl->Scene, character);
        result.Support.ContactPoint = FromJphR(character.GetGroundPosition());
        result.Support.Normal = FromJph(character.GetGroundNormal());
        result.Support.Velocity = FromJph(character.GetGroundVelocity());
    }

    return result;
}

Vec3d CharacterMover::GetPosition() const
{
    return FromJphR(Impl->Character->GetPosition());
}

void CharacterMover::SetPosition(const Vec3d& position)
{
    Impl->Character->SetPosition(ToJphR(position));
    Impl->SensorPosition = position;
}

Vec3d CharacterMover::GetVelocity() const
{
    return FromJph(Impl->Character->GetLinearVelocity());
}

void CharacterMover::ObserveSensors(EntityId entity, SensorOverlaps& observations)
{
    const auto& character = *Impl->Character;
    const Vec3d position = GetPosition();
    if (Impl->Scene->SensorCount != 0)
        ObserveSensorShape(Impl->Scene->System, *character.GetShape(), character.GetCenterOfMassTransform(),
                           position - Impl->SensorPosition, { entity, Impl->Collision }, observations);
    Impl->SensorPosition = position;
}
