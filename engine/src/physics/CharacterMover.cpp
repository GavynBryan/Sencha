#include <physics/CharacterMover.h>

#include "HitSource.h"
#include "PhysicsWorldImpl.h"
#include "SensorShapeQuery.h"
#include "StaticCollisionFilter.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>

#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>

#include <math/Angle.h>
#include <math/geometry/3d/UprightAlong.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

namespace
{
// The least a surface's normal rises for the backend to take it for a slope and not a wall.
constexpr float kLeastRiseOfGround = 1.0e-3f;

CharacterSupportKind ClassifySupport(const JPH::CharacterVirtual& character)
{
    switch (character.GetGroundState())
    {
    case JPH::CharacterBase::EGroundState::OnGround:
        return CharacterSupportKind::Stable;
    case JPH::CharacterBase::EGroundState::OnSteepGround:
        // A wall meets the capsule exactly where its rounded bottom ends, so it can count as under it.
        return character.GetGroundNormal().Dot(character.GetUp()) > kLeastRiseOfGround ? CharacterSupportKind::Steep
                                                                                      : CharacterSupportKind::None;
    case JPH::CharacterBase::EGroundState::NotSupported:
    case JPH::CharacterBase::EGroundState::InAir:
        break;
    }
    return CharacterSupportKind::None;
}

// What to take off the rise of a standing character whose ground has slowed: it falls onto it, as anything
// else there does, unless the ground slowed harder than things fall. Nothing for a jump.
float FallOntoSlowedGround(JPH::CharacterVirtual& character, const CharacterMoveRequest& request, const Vec3d& up,
                           const Vec3d& gravity)
{
    if (!request.AllowGroundSnap || !character.IsSupported())
        return 0.0f;
    character.UpdateGroundVelocity();
    const float rise = (request.Velocity - FromJph(character.GetGroundVelocity())).Dot(up);
    const float fall = -gravity.Dot(up) * request.DeltaSeconds;
    return rise > 0.0f && rise < fall ? rise + fall : 0.0f;
}

// The least a contact's normal rises for the backend to count it into the ground's normal.
constexpr float kLeastRiseCountedAsGround = 0.08f;

// Whether the ground's normal leans out from an edge the character is against, and so says which way a step is.
// Without one it leans only with the floor, or by its rounding.
bool GroundLeansFromAnEdge(const JPH::CharacterVirtual& character)
{
    return std::ranges::any_of(character.GetActiveContacts(), [&](const JPH::CharacterVirtual::Contact& contact) {
        return contact.mHadCollision && !contact.mWasDiscarded && character.IsSlopeTooSteep(contact.mSurfaceNormal)
            && contact.mSurfaceNormal.Dot(character.GetUp()) >= kLeastRiseCountedAsGround;
    });
}

// The backend fixes what of a character may hold it up when it is made.
class CapsuleCharacter final : public JPH::CharacterVirtual
{
public:
    using JPH::CharacterVirtual::CharacterVirtual;

    void SetSupportingVolume(const JPH::Plane& volume) { mSupportingVolume = volume; }
};

// The backend makes no capsule without a straight part, so one as short as it is wide has a millimetre.
JPH::Ref<JPH::Shape> CapsuleOf(float halfSegment, float radius)
{
    return new JPH::CapsuleShape(std::max(halfSegment, 0.0005f), radius);
}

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
    // It was put somewhere or made another size, so what it last touched is not what it touches.
    bool Placed = false;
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
    settings->mShape = CapsuleOf(cylinderHalfHeight, radius); // centered: position is capsule center
    settings->mInnerBodyShape = settings->mShape;
    settings->mInnerBodyLayer = PhysicsObjectLayers::CharacterBody;
    settings->mMaxSlopeAngle = ToRadians(config.SlopeLimitDegrees);
    settings->mMass = config.Mass;
    settings->mUp = ToJph(config.Up);
    settings->mCharacterPadding = std::max(0.0f, config.SkinWidth);
    settings->mPredictiveContactDistance = ContactScanDistance;
    settings->mSupportingVolume = RoundedBottom(cylinderHalfHeight);

    Impl->Character = new CapsuleCharacter(settings, ToJphR(position), ToJph(UprightAlong(config.Up)),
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

    const Vec3d up = request.UpAxis;
    StandAlong(up);

    // Gravity reaches the backend as a direction for its stair and floor-stick
    // passes only. Integrating it is locomotion's job: doing it here as well
    // would apply it twice, and the request that arrives is already the full
    // composed velocity.
    const Vec3d gravity = request.Gravity * request.GravityScale;

    const JPH::PhysicsSystem& system = Impl->Scene->System;
    const JPH::DefaultObjectLayerFilter characterLayers = system.GetDefaultLayerFilter(PhysicsObjectLayers::Character);
    const JPH::DefaultBroadPhaseLayerFilter broadPhase =
        system.GetDefaultBroadPhaseLayerFilter(PhysicsObjectLayers::Character);
    const StaticCollisionLayerFilter layers(characterLayers, request.StaticCollision);
    const MetByBodyFilter bodies(request.StaticCollision, Impl->Collision, Impl->Scene->PairFilters, Impl->Body(),
                                 FromJphR(character.GetPosition()));

    character.SetUp(ToJph(up));
    if (std::exchange(Impl->Placed, false))
        character.RefreshContacts(broadPhase, layers, bodies, {}, Impl->Scene->Temp);
    character.SetLinearVelocity(ToJph(request.Velocity - up * FallOntoSlowedGround(character, request, up, gravity)));

    JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
    updateSettings.mWalkStairsStepUp = request.AllowStairStep ? ToJph(up * Impl->StepHeight) : JPH::Vec3::sZero();
    updateSettings.mWalkStairsStepForwardTest = StairForwardTest;
    // More than any cosine: looks ahead the way it walks.
    if (!GroundLeansFromAnEdge(character))
        updateSettings.mWalkStairsCosAngleForwardContact = 2.0f;
    if (request.AllowGroundSnap)
    {
        updateSettings.mStickToFloorStepDown = ToJph(up * -Impl->GroundSnapDistance);
    }
    else
    {
        updateSettings.mStickToFloorStepDown = JPH::Vec3::sZero();
    }

    character.ExtendedUpdate(
        request.DeltaSeconds,
        ToJph(gravity),
        updateSettings,
        broadPhase,
        layers,
        bodies,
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
        result.Support.SurfaceKind = ground.Surface.Kind;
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
    Impl->Placed = true;
}

void CharacterMover::StandAlong(const Vec3d& up)
{
    assert(std::abs(up.SqrMagnitude() - 1.0f) < 1.0e-3f && "a character stands along a unit direction");
    if (up == FromJph(Impl->Character->GetUp()))
        return;
    // The backend places the inner body by its up, so that goes first.
    Impl->Character->SetUp(ToJph(up));
    Impl->Character->SetRotation(ToJph(UprightAlong(up)));
    Impl->Placed = true;
}

void CharacterMover::SetCapsule(float radius, float halfSegment)
{
    CapsuleCharacter& character = *Impl->Character;
    const JPH::RefConst<JPH::Shape> capsule = CapsuleOf(halfSegment, radius);
    // As deep as can be, which is without looking: the caller has.
    (void)character.SetShape(capsule, FLT_MAX, {}, {}, {}, {}, Impl->Scene->Temp);
    character.SetInnerBodyShape(capsule);
    character.SetSupportingVolume(RoundedBottom(halfSegment));
    Impl->Placed = true;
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
