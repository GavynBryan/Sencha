#include <physics/CharacterMover.h>

#include "HitSource.h"
#include "PhysicsWorldImpl.h"
#include "SensorShapeQuery.h"
#include "StaticCollisionFilter.h"

#include <algorithm>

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

// Metres per second upward that a request may ask for and still be standing.
constexpr float kStandingRise = 1.0e-3f;

// How much of the request's upward speed it has only from ground that no longer rises as fast. Nothing
// for a jump, nor where the ground stops so hard that what stood on it flies higher than a snap reaches.
float RiseTheGroundLost(JPH::CharacterVirtual& character, const CharacterMoveRequest& request, const Vec3d& up,
                        float snapDistance)
{
    const float groundRose = request.GroundVelocity.Dot(up);
    if (!request.AllowGroundSnap || !character.IsSupported() || request.Velocity.Dot(up) - groundRose > kStandingRise)
        return 0.0f;
    character.UpdateGroundVelocity();
    const float lost = groundRose - std::max(0.0f, FromJph(character.GetGroundVelocity()).Dot(up));
    const float falling = (request.Gravity * request.GravityScale).Magnitude();
    return lost > 0.0f && lost * lost <= 2.0f * falling * snapDistance ? lost : 0.0f;
}

// The backend fixes what of a character may hold it up when it is made.
class CapsuleCharacter final : public JPH::CharacterVirtual
{
public:
    using JPH::CharacterVirtual::CharacterVirtual;

    void SetSupportingVolume(const JPH::Plane& volume) { mSupportingVolume = volume; }
};

// Only what touches the rounded bottom holds it up, never what its side brushes.
JPH::Plane RoundedBottom(float halfSegment)
{
    return JPH::Plane(JPH::Vec3::sAxisY(), halfSegment);
}
} // namespace

struct CharacterMoverImpl
{
    CharacterMoverImpl() = default;
    CharacterMoverImpl(const CharacterMoverImpl&) = delete;
    CharacterMoverImpl& operator=(const CharacterMoverImpl&) = delete;
    // The backend removes the character's body with it and tells nobody.
    ~CharacterMoverImpl()
    {
        if (Scene != nullptr)
            (void)Scene->PairFilters.Forget(Body());
    }

    [[nodiscard]] PhysicsBodyId Body() const
    {
        return Character != nullptr ? FromJph(Character->GetInnerBodyID()) : PhysicsBodyId{};
    }

    PhysicsWorldImpl* Scene = nullptr;
    JPH::Ref<CapsuleCharacter> Character;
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
    settings->mSupportingVolume = RoundedBottom(cylinderHalfHeight);

    Impl->Character = new CapsuleCharacter(settings, ToJphR(position), JPH::Quat::sIdentity(),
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

    character.SetUp(ToJph(up));
    character.SetLinearVelocity(
        ToJph(request.Velocity - up * RiseTheGroundLost(character, request, up, Impl->GroundSnapDistance)));

    JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
    updateSettings.mWalkStairsStepUp = request.AllowStairStep ? ToJph(up * Impl->StepHeight) : JPH::Vec3::sZero();
    updateSettings.mWalkStairsStepForwardTest = StairForwardTest;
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
        MetByBodyFilter(request.StaticCollision, Impl->Collision, Impl->Scene->PairFilters, Impl->Body()),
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
        const TriangleSource ground =
            SourceOfHit(*Impl->Scene, character.GetGroundBodyID(), character.GetGroundSubShapeID());
        result.Support.Surface = ground.Entity;
        result.Support.OnCarriedGeometry = ground.Carried;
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

PhysicsBodyId CharacterMover::Body() const
{
    return Impl->Body();
}

void CharacterMover::SetPosition(const Vec3d& position)
{
    Impl->Character->SetPosition(ToJphR(position));
    Impl->SensorPosition = position;
}

void CharacterMover::SetCapsule(float radius, float halfSegment)
{
    CapsuleCharacter& character = *Impl->Character;
    const JPH::RefConst<JPH::Shape> capsule = new JPH::CapsuleShape(halfSegment, radius);
    // As deep as can be, which is without looking: the caller has.
    (void)character.SetShape(capsule, FLT_MAX, {}, {}, {}, {}, Impl->Scene->Temp);
    character.SetInnerBodyShape(capsule);
    character.SetSupportingVolume(RoundedBottom(halfSegment));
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
