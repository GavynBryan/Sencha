#include <physics/CharacterMover.h>

#include "CharacterBlows.h"
#include "CharacterContacts.h"
#include "HitSource.h"
#include "PhysicsWorldImpl.h"
#include "SensorShapeQuery.h"
#include "StaticCollisionFilter.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <utility>

#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>

#include <math/Angle.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

namespace
{
// The least a surface's normal rises for the backend to take it for a slope and not a wall.
constexpr float kLeastRiseOfASlope = 1.0e-3f;

CharacterSupportKind ClassifySupport(const JPH::CharacterVirtual& character)
{
    switch (character.GetGroundState())
    {
    case JPH::CharacterBase::EGroundState::OnGround:
        return CharacterSupportKind::Stable;
    case JPH::CharacterBase::EGroundState::OnSteepGround:
        // A wall meets the capsule exactly where its rounded bottom ends, so it can count as under it.
        return character.GetGroundNormal().Dot(character.GetUp()) > kLeastRiseOfASlope ? CharacterSupportKind::Steep
                                                                                      : CharacterSupportKind::None;
    case JPH::CharacterBase::EGroundState::NotSupported:
    case JPH::CharacterBase::EGroundState::InAir:
        break;
    }
    return CharacterSupportKind::None;
}

// How fast the ground a character stands on goes up, in the character's own seconds. Zero for none.
float RiseOfGround(JPH::CharacterVirtual& character, const CharacterMoveRequest& request, const Vec3d& up)
{
    if (!character.IsSupported() || request.TimeScale <= 0.0f)
        return 0.0f;
    character.UpdateGroundVelocity();
    return FromJph(character.GetGroundVelocity()).Dot(up) / request.TimeScale;
}

// What to take off the rise of a standing character whose ground has slowed: it falls onto it, as anything
// else there does, unless the ground slowed harder than things fall. Nothing for a jump.
float FallOntoSlowedGround(JPH::CharacterVirtual& character, const CharacterMoveRequest& request, const Vec3d& up,
                           const Vec3d& gravity)
{
    if (!request.AllowGroundSnap || !character.IsSupported())
        return 0.0f;
    const float rise = request.Velocity.Dot(up) - RiseOfGround(character, request, up);
    const float fall = -gravity.Dot(up) * request.DeltaSeconds;
    return rise > 0.0f && rise < fall ? rise + fall : 0.0f;
}

// The character's velocity is in its own time, and that of what strikes it in the world's.
JPH::Vec3 TakeBlowsInWorldTime(PhysicsWorldImpl& world, const JPH::CharacterVirtual& character, JPH::Vec3Arg velocity,
                               const CharacterMoveRequest& request, const JPH::ObjectLayerFilter& layers,
                               const JPH::BodyFilter& bodies)
{
    if (request.TimeScale <= 0.0f)
        return velocity;
    return TakeBlows(world, character, velocity * request.TimeScale, request.DeltaSeconds / request.TimeScale, layers,
                     bodies)
        / request.TimeScale;
}

// The least a contact's normal rises to enter the ground's normal: JPH::CharacterVirtual::UpdateSupportingContact.
// engine/CMakeLists.txt checks the backend still has it.
constexpr float kLeastRiseAveragedIntoGroundNormal = 0.08f;

// The backend fixes what of a character may hold it up when it is made.
class CapsuleCharacter final : public JPH::CharacterVirtual
{
public:
    using JPH::CharacterVirtual::CharacterVirtual;

    void SetSupportingVolume(const JPH::Plane& volume) { mSupportingVolume = volume; }

    // Whether a contact too steep to stand on is one the backend averages into the ground's normal, as it
    // chooses them: not discarded, not in front of the supporting volume in the character's own space.
    [[nodiscard]] bool HasSteepContactInGroundNormal() const
    {
        const JPH::RMat44 toLocal = JPH::RMat44::sInverseRotationTranslation(GetRotation(), GetPosition());
        return std::ranges::any_of(GetActiveContacts(), [&](const Contact& contact) {
            return contact.mHadCollision && !contact.mWasDiscarded
                && mSupportingVolume.SignedDistance(JPH::Vec3(toLocal * contact.mPosition)) <= 0.0f
                && contact.mSurfaceNormal.Dot(GetUp()) >= kLeastRiseAveragedIntoGroundNormal
                && IsSlopeTooSteep(contact.mSurfaceNormal);
        });
    }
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
    explicit CharacterMoverImpl(PhysicsWorldImpl& scene)
        : Scene(&scene)
        , Contacts(scene)
    {
    }
    CharacterMoverImpl(const CharacterMoverImpl&) = delete;
    CharacterMoverImpl& operator=(const CharacterMoverImpl&) = delete;
    // The backend removes the character's body with it and tells nobody.
    ~CharacterMoverImpl()
    {
        Scene->PairFilters.Forget(Body());
        Scene->Characters.Forget(Body());
        Scene->Images.SetOpeningOfCharacter(Body(), nullptr);
    }

    [[nodiscard]] PhysicsBodyId Body() const
    {
        return Character != nullptr ? FromJph(Character->GetInnerBodyID()) : PhysicsBodyId{};
    }

    // Its body's, so that one call changes what strikes it and what stops it.
    [[nodiscard]] CollisionFilter Collision() const
    {
        const JPH::Body* const body = BodyOf(*Scene, Body());
        return body != nullptr ? CollisionOf(body->GetCollisionGroup()) : CollisionWithoutBody;
    }

    PhysicsWorldImpl* Scene;
    JPH::Ref<CapsuleCharacter> Character;
    CharacterContacts Contacts;
    float StepHeight = 0.35f;
    float GroundSnapDistance = 0.25f;
    Vec3d SensorPosition{};
    CollisionFilter CollisionWithoutBody; // for a character the full world refused a body
    // It was put somewhere or made another size, so what it last touched is not what it touches.
    bool Placed = false;
};

CharacterMover::CharacterMover(PhysicsWorld& world, const CharacterMoverConfig& config, const Vec3d& position)
    : Impl(std::make_unique<CharacterMoverImpl>(world.Internal()))
{
    Impl->StepHeight = std::max(0.0f, config.StepHeight);
    Impl->GroundSnapDistance = std::max(0.0f, config.GroundSnapDistance);
    Impl->SensorPosition = position;
    Impl->CollisionWithoutBody = config.Collision;

    const float radius = config.Radius;
    const float cylinderHalfHeight = std::max(0.0f, config.Height * 0.5f - radius);

    JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
    settings->mShape = CapsuleOf(cylinderHalfHeight, radius); // centered: position is capsule center
    settings->mInnerBodyShape = settings->mShape;
    settings->mInnerBodyLayer = PhysicsObjectLayers::CharacterBody;
    settings->mMaxSlopeAngle = ToRadians(config.SlopeLimitDegrees);
    settings->mMass = config.Mass;
    settings->mMaxStrength = config.PushStrength;
    settings->mUp = ToJph(config.Up);
    settings->mCharacterPadding = std::max(0.0f, config.SkinWidth);
    settings->mPredictiveContactDistance = ContactScanDistance;
    settings->mSupportingVolume = RoundedBottom(cylinderHalfHeight);

    Impl->Character = new CapsuleCharacter(settings, ToJphR(position), ToJph(ShortestTurnFromUp(config.Up)),
                                                PackEntity(config.Owner), &Impl->Scene->System);
    if (Impl->Character->GetInnerBodyID().IsInvalid())
        ++Impl->Scene->CapacityFailures.BodiesRefused;
    else
    {
        Impl->Scene->System.GetBodyInterface().SetCollisionGroup(Impl->Character->GetInnerBodyID(),
                                                                 GroupOf(config.Collision));
        Impl->Scene->Characters.Add(Impl->Body(), *Impl->Character);
    }
}

namespace
{
// What the capsule meets from where it is, with `source` as the level's static geometry.
struct WhatItMeets
{
    WhatItMeets(const CharacterMoverImpl& mover, const StaticCollisionSource& source)
        : CharacterLayers(mover.Scene->System.GetDefaultLayerFilter(PhysicsObjectLayers::Character))
        , BroadPhase(mover.Scene->System.GetDefaultBroadPhaseLayerFilter(PhysicsObjectLayers::Character))
        , Layers(CharacterLayers, source)
        , Bodies(source, mover.Collision(), *mover.Scene, mover.Body(), FromJphR(mover.Character->GetPosition()))
    {
    }

    JPH::DefaultObjectLayerFilter CharacterLayers;
    JPH::DefaultBroadPhaseLayerFilter BroadPhase;
    StaticCollisionLayerFilter Layers;
    MetByBodyFilter Bodies;
};
} // namespace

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

    const WhatItMeets met(*Impl, request.StaticCollision);
    const auto& [characterLayers, broadPhase, layers, bodies] = met;

    Impl->Contacts.ListenTo(character);
    if (std::exchange(Impl->Placed, false))
        character.RefreshContacts(broadPhase, layers, bodies, {}, Impl->Scene->Temp);
    const Vec3d wanted = request.Velocity - up * FallOntoSlowedGround(character, request, up, gravity);
    character.SetLinearVelocity(TakeBlowsInWorldTime(*Impl->Scene, character, ToJph(wanted), request, layers, bodies));

    JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
    updateSettings.mWalkStairsStepUp = request.AllowStairStep ? ToJph(up * Impl->StepHeight) : JPH::Vec3::sZero();
    updateSettings.mWalkStairsStepForwardTest = StairForwardTest;
    // This tick's ground normal is not known yet, so this reads the contacts the last tick left.
    // More than any cosine: looks ahead the way it walks.
    if (!Impl->Character->HasSteepContactInGroundNormal())
        updateSettings.mWalkStairsCosAngleForwardContact = 2.0f;
    if (request.AllowGroundSnap)
    {
        updateSettings.mStickToFloorStepDown = ToJph(up * -Impl->GroundSnapDistance);
    }
    else
    {
        updateSettings.mStickToFloorStepDown = JPH::Vec3::sZero();
    }

    const Vec3d before = FromJphR(character.GetPosition());
    const float groundRise = RiseOfGround(character, request, up);
    Impl->Contacts.BeginMove(request.DeltaSeconds);
    character.ExtendedUpdate(
        request.DeltaSeconds,
        ToJph(gravity),
        updateSettings,
        broadPhase,
        layers,
        bodies,
        {},
        Impl->Scene->Temp);
    // The backend keeps no one on the floor who moved up, though the floor may have risen as fast.
    const float noHigher = std::max(1.0e-4f, 4.0f * std::numeric_limits<float>::epsilon() * std::abs(before.Dot(up)));
    const float climbed = (FromJphR(character.GetPosition()) - before).Dot(up);
    if (request.AllowGroundSnap && groundRise > 0.0f && !character.IsSupported()
        && climbed <= groundRise * request.DeltaSeconds + noHigher)
        character.StickToFloor(updateSettings.mStickToFloorStepDown, broadPhase, layers, bodies, {}, Impl->Scene->Temp);
    Impl->Contacts.EndMove(character, ToJph(gravity));

    CharacterMoveResult result;
    result.Position = FromJphR(character.GetPosition());
    // The achieved velocity, not the requested one: sliding off a slope or
    // hitting a ceiling is exactly what the caller needs to see.
    result.Velocity = FromJph(character.GetLinearVelocity());
    Impl->Scene->Characters.NoteMove(Impl->Body(), result.Velocity * request.TimeScale);

    result.Support.Kind = ClassifySupport(character);
    if (result.Support.Kind != CharacterSupportKind::None)
    {
        const TriangleSource ground =
            SourceOfHit(*Impl->Scene, character.GetGroundBodyID(), character.GetGroundSubShapeID());
        result.Support.Surface = ground.Entity;
        result.Support.SurfaceKind = ground.Surface.Kind;
        result.Support.SurfaceFriction = ground.Surface.Friction;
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
    // SetUp goes first: SetRotation places the inner body by the up it finds. Turned, the capsule touches other things
    // than it last did, so the next move looks afresh.
    Impl->Character->SetUp(ToJph(up));
    Impl->Character->SetRotation(ToJph(ShortestTurnFromUp(up)));
    Impl->Placed = true;
}

void CharacterMover::FindContacts(const Vec3d& velocity, bool stands, const StaticCollisionSource& source)
{
    JPH::CharacterVirtual& character = *Impl->Character;
    const WhatItMeets met(*Impl, source);
    Impl->Contacts.ListenTo(character);
    character.SetLinearVelocity(ToJph(velocity));
    character.RefreshContacts(met.BroadPhase, met.Layers, met.Bodies, {}, Impl->Scene->Temp);
    if (stands && !character.IsSupported())
    {
        // A move leaves whoever stands on a rising floor a tick's rise above it. The floor is felt for, and no one moved.
        const JPH::RVec3 position = character.GetPosition();
        character.StickToFloor(-Impl->GroundSnapDistance * character.GetUp(), met.BroadPhase, met.Layers, met.Bodies, {},
                               Impl->Scene->Temp);
        character.SetPosition(position);
    }
    Impl->Placed = false;
}

void CharacterMover::SetAside(bool aside)
{
    Impl->Scene->Characters.SetAside(Impl->Body(), aside);
}

void CharacterMover::StandAtOpening(const KeyedAperture* aperture)
{
    Impl->Scene->Images.SetOpeningOfCharacter(Impl->Body(), aperture);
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
                           position - Impl->SensorPosition, { entity, Impl->Collision() }, observations);
    Impl->SensorPosition = position;
}
