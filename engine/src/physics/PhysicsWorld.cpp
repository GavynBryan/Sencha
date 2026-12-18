#include <physics/PhysicsWorld.h>

#include "CollisionShapeCacheImpl.h"
#include "JoltStartup.h"
#include "PhysicsWorldImpl.h"
#include "SensorShapeQuery.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/EActivation.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>

#include <math/geometry/3d/Aabb3d.h>
#include <physics/CollisionShapeCache.h>
#include <physics/RigidBodyBinding.h>

#include <cassert>
#include <algorithm>
#include <cmath>

PhysicsWorld::PhysicsWorld(const PhysicsWorldConfig& config)
    : Impl(nullptr)
{
    EnsureJoltRegistered();
    Impl = std::make_unique<PhysicsWorldImpl>();
    Impl->System.Init(
        config.MaxBodies,
        0,
        config.MaxBodyPairs,
        config.MaxContactConstraints,
        Impl->BroadPhaseLayers,
        Impl->ObjectVsBroadPhase,
        Impl->ObjectVsObject);
    Impl->System.SetGravity(ToJph(config.Gravity));
    Impl->System.SetContactListener(&Impl->Contacts);
    Impl->MaxDriveClosingSpeed = config.MaxDriveClosingSpeed;
    Impl->MaxDriveClosingAngularSpeed = config.MaxDriveClosingAngularSpeed;
}

PhysicsWorld::~PhysicsWorld() = default;
PhysicsWorld::PhysicsWorld(PhysicsWorld&&) noexcept = default;
PhysicsWorld& PhysicsWorld::operator=(PhysicsWorld&&) noexcept = default;

void PhysicsWorld::SetShapeCache(const CollisionShapeCache* cache)
{
    ShapeCache = cache;
}

void PhysicsWorld::ObserveBodySensors(PhysicsBodyId id, Vec3d& previousPosition,
                                      SensorOverlaps& observations) const
{
    JPH::ShapeRefC shape;
    JPH::RMat44 pose;
    Vec3d displacement;
    EntityId entity;
    CollisionFilter collision;
    {
        JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), ToJph(id));
        if (!lock.Succeeded())
            return;
        const JPH::Body& body = lock.GetBody();
        if (body.IsStatic() || body.IsSensor())
            return;
        const Vec3d position = FromJphR(body.GetPosition());
        displacement = position - previousPosition;
        previousPosition = position;
        if (Impl->SensorCount == 0)
            return;
        shape = body.GetShape();
        pose = body.GetCenterOfMassTransform();
        entity = UnpackEntity(body.GetUserData());
        collision = CollisionOf(body.GetCollisionGroup());
    }
    ObserveSensorShape(Impl->System, *shape, pose, displacement, { entity, collision }, observations);
}

uint32_t PhysicsWorld::SensorCount() const
{
    return Impl->SensorCount;
}

void PhysicsWorld::ObserveSensors(SensorOverlaps& observations)
{
    for (auto& activator : Impl->SensorActivators)
    {
        ObserveBodySensors(activator.Body, activator.PreviousPosition, observations);
    }
}

namespace
{
float DeltaAxisAngle(const Quatf& from, const Quatf& to, Vec3d& axisOut)
{
    Quatf delta = (to * from.Inverse()).Normalized();
    if (delta.W < 0.0f)
        delta = Quatf(-delta.X, -delta.Y, -delta.Z, -delta.W);

    const float w = delta.W > 1.0f ? 1.0f : delta.W;
    const float angle = 2.0f * JPH::ACos(w);
    const float s = std::sqrt(1.0f - w * w);
    if (s < 1e-6f || angle < 1e-6f)
    {
        axisOut = Vec3d::Zero();
        return 0.0f;
    }
    axisOut = Vec3d(delta.X / s, delta.Y / s, delta.Z / s);
    return angle;
}
} // namespace

const PhysicsCapacityFailures& PhysicsWorld::GetCapacityFailures() const
{
    return Impl->CapacityFailures;
}

void PhysicsWorld::Step(float dt, int collisionSteps)
{
    DriveConstraints(dt);
    Impl->Contacts.BeginStep(dt / static_cast<float>(collisionSteps));
    if (Impl->System.Update(dt, collisionSteps, &Impl->Temp, &Impl->Jobs) != JPH::EPhysicsUpdateError::None)
        ++Impl->CapacityFailures.OverflowedSteps;
    Impl->Contacts.EndStep();
}

// Locked velocity-drive prototype. The target pose is the frame at the start of
// this step; its supplied velocity predicts motion through the step. The drive
// closes error at the follower attachment frame, then derives the body-center
// velocity that realizes that frame twist.
void PhysicsWorld::DriveConstraints(float dt)
{
    if (dt <= 0.0f)
        return;

    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();

    for (ConstraintSlot& held : Impl->Constraints)
    {
        DrivenPose* const driven = std::get_if<DrivenPose>(&held.Held);
        if (driven == nullptr)
            continue;
        DrivenPose& slot = *driven;

        if (!slot.Refreshed)
        {
            assert(false && "Driven pose constraint not refreshed since the last step: "
                            "orchestration must SetDrivenPoseTarget every step.");
            ++Impl->StaleRefreshes;
            continue;
        }
        slot.Refreshed = false;

        const JPH::BodyID body = ToJph(slot.Follower);

        const Quatf desiredRot =
            (slot.Target.WorldFrame.Rotation * slot.FollowerLocalFrame.Rotation.Inverse())
                .Normalized();
        const Vec3d desiredOffset =
            desiredRot.RotateVector(slot.FollowerLocalFrame.Position);
        const Vec3d desiredPos = slot.Target.WorldFrame.Position - desiredOffset;

        if (slot.Target.Teleported)
        {
            const Vec3d bodyCenterVelocity =
                slot.Target.LinearVelocity
                - slot.Target.AngularVelocity.Cross(desiredOffset);
            TeleportBody(slot.Follower, desiredPos, desiredRot);
            bodies.SetLinearVelocity(body, ToJph(bodyCenterVelocity));
            bodies.SetAngularVelocity(body, ToJph(slot.Target.AngularVelocity));
            slot.Telemetry = PhysicsConstraintTelemetry{};
            continue;
        }

        const BodyTransform pose{ FromJphR(bodies.GetPosition(body)),
                                  FromJph(bodies.GetRotation(body)) };
        const Vec3d actualOffset =
            pose.Rotation.RotateVector(slot.FollowerLocalFrame.Position);
        const Vec3d actualFramePosition = pose.Position + actualOffset;
        const Vec3d framePositionError =
            slot.Target.WorldFrame.Position - actualFramePosition;

        Vec3d axis;
        const float angularError = DeltaAxisAngle(pose.Rotation, desiredRot, axis);

        Vec3d closing = framePositionError * (1.0f / dt);
        const float closingSpeed = closing.Magnitude();
        if (closingSpeed > Impl->MaxDriveClosingSpeed)
            closing = closing * (Impl->MaxDriveClosingSpeed / closingSpeed);

        float closingAngular = angularError / dt;
        if (closingAngular > Impl->MaxDriveClosingAngularSpeed)
            closingAngular = Impl->MaxDriveClosingAngularSpeed;

        const Vec3d angularVelocity =
            axis * closingAngular + slot.Target.AngularVelocity;
        const Vec3d desiredFrameVelocity =
            closing + slot.Target.LinearVelocity;
        const Vec3d bodyCenterVelocity =
            desiredFrameVelocity - angularVelocity.Cross(actualOffset);

        bodies.SetLinearVelocity(body, ToJph(bodyCenterVelocity));
        bodies.SetAngularVelocity(body, ToJph(angularVelocity));

        slot.Telemetry.PositionError = framePositionError.Magnitude();
        slot.Telemetry.AngularError = angularError;
        slot.Telemetry.CommandedLinearSpeed = bodyCenterVelocity.Magnitude();
        slot.Telemetry.CommandedAngularSpeed = angularVelocity.Magnitude();
    }
}

namespace
{
void RecordStaticChange(PhysicsWorldImpl& impl, const JPH::AABox& bounds)
{
    if (!impl.TrackingStaticChanges)
        return;
    const Aabb3d box(FromJph(bounds.mMin), FromJph(bounds.mMax));
    if (impl.StaticChanges.size() < PhysicsWorld::MaxStaticChangeBoxes)
        impl.StaticChanges.push_back(box);
    else
        impl.StaticChanges.back().ExpandToInclude(box);
}

// In id order, so what the step does next does not depend on which was named first.
void WakePair(PhysicsWorldImpl& impl, PhysicsBodyId a, PhysicsBodyId b)
{
    JPH::BodyInterface& bodies = impl.System.GetBodyInterface();
    bodies.ActivateBody(ToJph(PhysicsBodyId{ std::min(a.Value, b.Value) }));
    bodies.ActivateBody(ToJph(PhysicsBodyId{ std::max(a.Value, b.Value) }));
}

template <typename Constraint>
PhysicsConstraintId HoldConstraint(PhysicsWorldImpl& impl, Constraint&& constraint)
{
    uint32_t index = static_cast<uint32_t>(impl.Constraints.size());
    if (impl.FreeConstraintSlots.empty())
    {
        impl.Constraints.emplace_back();
    }
    else
    {
        index = impl.FreeConstraintSlots.back();
        impl.FreeConstraintSlots.pop_back();
    }
    ConstraintSlot& slot = impl.Constraints[index];
    slot.Held = std::forward<Constraint>(constraint);
    ++impl.AliveConstraints;
    return PhysicsConstraintId{ index, slot.Generation };
}

void ReleaseConstraint(PhysicsWorldImpl& impl, uint32_t index)
{
    ConstraintSlot& slot = impl.Constraints[index];
    if (const FixedJoint* joint = std::get_if<FixedJoint>(&slot.Held))
    {
        impl.System.RemoveConstraint(joint->Joint);
        WakePair(impl, joint->First, joint->Second);
    }
    slot.Held = std::monostate{};
    ++slot.Generation;
    impl.FreeConstraintSlots.push_back(index);
    --impl.AliveConstraints;
}

bool Constrains(const ConstraintSlot& slot, PhysicsBodyId body)
{
    if (const DrivenPose* driven = std::get_if<DrivenPose>(&slot.Held))
        return driven->Follower == body;
    const FixedJoint* joint = std::get_if<FixedJoint>(&slot.Held);
    return joint != nullptr && (joint->First == body || joint->Second == body);
}

// Anchored where the two centres of mass balance, or on the one that moves, which is
// where the solver corrects an error with the least turning.
JPH::Ref<JPH::Constraint> MakeFixedJoint(JPH::Body& a, JPH::Body& b, const BodyTransform& bInA, uint32_t order)
{
    const JPH::Quat turn = ToJph(bInA.Rotation.Normalized());
    const JPH::Vec3 centreA = a.GetShape()->GetCenterOfMass();
    const JPH::Vec3 centreB = b.GetShape()->GetCenterOfMass();
    const JPH::Vec3 offset = ToJph(bInA.Position);
    const float shareA = InverseMass(a) / (InverseMass(a) + InverseMass(b));
    const JPH::Vec3 anchorInA = shareA * centreA + (1.0f - shareA) * (offset + turn * centreB);

    JPH::FixedConstraintSettings settings;
    settings.mConstraintPriority = order;
    settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    settings.mPoint1 = JPH::RVec3(anchorInA - centreA);
    settings.mAxisX1 = turn.RotateAxisX();
    settings.mAxisY1 = turn.RotateAxisY();
    settings.mPoint2 = JPH::RVec3(turn.InverseRotate(anchorInA - offset) - centreB);
    return settings.Create(a, b);
}

// A negative friction or speed limit is meaningless to the backend.
float AtLeastZero(float value)
{
    return std::max(value, 0.0f);
}
} // namespace

PhysicsBodyId PhysicsWorld::AddBody(const BodyDesc& desc)
{
    JPH::ShapeRefC shape;
    if (desc.MeshShape.IsValid() && ShapeCache != nullptr)
        shape = ShapeCache->Internal().Resolve(desc.MeshShape);
    else
        shape = BuildShape(desc.Shape);
    if (shape == nullptr)
        return PhysicsBodyId{};

    JPH::BodyCreationSettings settings(
        shape,
        ToJphR(desc.Position),
        ToJph(desc.Rotation),
        ToJph(desc.Motion),
        ToObjectLayer(desc.Layer));
    settings.mIsSensor = desc.IsTrigger;
    settings.mUserData = desc.UserData;
    settings.mGravityFactor = desc.GravityScale;
    settings.mLinearDamping = desc.LinearDamping;
    settings.mAngularDamping = desc.AngularDamping;
    settings.mMotionQuality = ToJph(desc.MotionQuality);
    settings.mMaxLinearVelocity = AtLeastZero(desc.MaxSpeed);
    settings.mFriction = AtLeastZero(desc.Friction);
    settings.mRestitution = desc.Restitution;
    const CollisionFilter kindDefault = DefaultCollisionFilter(desc.Motion);
    const CollisionFilter collision = desc.Collision.value_or(kindDefault);
    settings.mCollisionGroup = GroupOf(collision);
    // A moving body crosses the level's flat seams, between two cells of it
    // too, without striking the edges there.
    settings.mEnhancedInternalEdgeRemoval = desc.Motion == BodyMotion::Dynamic && !desc.IsTrigger;
    if (desc.Motion == BodyMotion::Dynamic && desc.Mass > 0.0f)
    {
        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = desc.Mass;
    }

    const JPH::EActivation activation = desc.Motion == BodyMotion::Static || desc.StartAsleep
        ? JPH::EActivation::DontActivate
        : JPH::EActivation::Activate;

    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    const JPH::BodyID id = bodies.CreateAndAddBody(settings, activation);
    if (id.IsInvalid())
        ++Impl->CapacityFailures.BodiesRefused;
    Impl->PairFilters.NoteChannels(FromJph(id), collision, kindDefault);
    if (!id.IsInvalid() && desc.ReportsContacts)
        Impl->Contacts.SetReports(FromJph(id), true);
    if (!id.IsInvalid() && desc.IsTrigger && desc.Layer == CollisionLayer::Trigger)
        ++Impl->SensorCount;
    if (!id.IsInvalid() && desc.Layer == CollisionLayer::LocalCollision)
        Impl->PairFilters.AddLocalSet(FromJph(id));
    if (!id.IsInvalid() && desc.Motion != BodyMotion::Static && !desc.IsTrigger)
        Impl->SensorActivators.push_back({ FromJph(id), desc.Position });
    if (!id.IsInvalid() && !desc.TriangleSources.empty())
        Impl->TriangleSources.emplace(id.GetIndexAndSequenceNumber(),
                                      std::vector<TriangleSource>(desc.TriangleSources.begin(),
                                                                  desc.TriangleSources.end()));
    if (!id.IsInvalid() && desc.Layer == CollisionLayer::Static && !desc.IsTrigger)
    {
        const JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), id);
        if (lock.Succeeded())
            RecordStaticChange(*Impl, lock.GetBody().GetWorldSpaceBounds());
    }
    return FromJph(id);
}

void PhysicsWorld::RemoveBody(PhysicsBodyId id)
{
    if (!id.IsValid())
        return;

    std::erase_if(Impl->SensorActivators, [id](const auto& activator) { return activator.Body == id; });

    for (uint32_t i = 0; i < Impl->Constraints.size(); ++i)
        if (Constrains(Impl->Constraints[i], id))
            ReleaseConstraint(*Impl, i);
    const std::vector<PhysicsBodyId> stoodOnIt = Impl->PairFilters.Forget(id);

    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    const JPH::BodyID bid = ToJph(id);

    bool wakesNeighbours = false;
    bool solidStatic = false;
    JPH::AABox bounds;
    {
        JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), bid);
        if (lock.Succeeded())
        {
            if (lock.GetBody().IsSensor()
                && lock.GetBody().GetObjectLayer() == PhysicsObjectLayers::Trigger)
                --Impl->SensorCount;
            bounds = lock.GetBody().GetWorldSpaceBounds();
            // Only the bodies that named a local collision set can rest on it.
            wakesNeighbours = lock.GetBody().GetObjectLayer() != PhysicsObjectLayers::LocalCollision;
            solidStatic = lock.GetBody().GetObjectLayer() == PhysicsObjectLayers::Static && !lock.GetBody().IsSensor();
        }
    }

    if (solidStatic)
        RecordStaticChange(*Impl, bounds);

    bodies.RemoveBody(bid);
    bodies.DestroyBody(bid);
    Impl->TriangleSources.erase(id.Value);
    Impl->Contacts.SetReports(id, false);
    for (const PhysicsBodyId body : stoodOnIt)
        WakeBody(body);

    if (wakesNeighbours)
    {
        bounds.ExpandBy(JPH::Vec3::sReplicate(0.1f));
        const JPH::BroadPhaseLayerFilter allBroadPhase;
        const JPH::ObjectLayerFilter allObjects;
        bodies.ActivateBodiesInAABox(bounds, allBroadPhase, allObjects);
    }
}

BodyTransform PhysicsWorld::GetBodyTransform(PhysicsBodyId id) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    const JPH::BodyID bid = ToJph(id);
    return BodyTransform{ FromJphR(bodies.GetPosition(bid)), FromJph(bodies.GetRotation(bid)) };
}

void PhysicsWorld::SetBodyTransform(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation)
{
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    bodies.SetPositionAndRotation(ToJph(id), ToJphR(position), ToJph(rotation), JPH::EActivation::Activate);
}

void PhysicsWorld::TeleportBody(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation)
{
    SetBodyTransform(id, position, rotation);
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    if (bodies.GetMotionType(ToJph(id)) == JPH::EMotionType::Kinematic)
        bodies.SetLinearAndAngularVelocity(ToJph(id), JPH::Vec3::sZero(), JPH::Vec3::sZero());
    const auto activator = std::find_if(Impl->SensorActivators.begin(), Impl->SensorActivators.end(),
        [id](const auto& candidate) { return candidate.Body == id; });
    if (activator != Impl->SensorActivators.end())
        activator->PreviousPosition = position;
}

void PhysicsWorld::MoveKinematicBody(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation, float dt)
{
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    if (!(dt > 0.0f) || bodies.GetMotionType(ToJph(id)) != JPH::EMotionType::Kinematic)
    {
        SetBodyTransform(id, position, rotation);
        return;
    }
    bodies.MoveKinematic(ToJph(id), ToJphR(position), ToJph(rotation), dt);
}

Vec3d PhysicsWorld::GetLinearVelocity(PhysicsBodyId id) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    return FromJph(bodies.GetLinearVelocity(ToJph(id)));
}

void PhysicsWorld::SetLinearVelocity(PhysicsBodyId id, const Vec3d& velocity)
{
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    bodies.SetLinearVelocity(ToJph(id), ToJph(velocity));
}

Vec3d PhysicsWorld::GetAngularVelocity(PhysicsBodyId id) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    return FromJph(bodies.GetAngularVelocity(ToJph(id)));
}

void PhysicsWorld::SetAngularVelocity(PhysicsBodyId id, const Vec3d& velocity)
{
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    bodies.SetAngularVelocity(ToJph(id), ToJph(velocity));
}

void PhysicsWorld::SetGravity(const Vec3d& acceleration)
{
    const JPH::Vec3 gravity = ToJph(acceleration);
    if (Impl->System.GetGravity() == gravity)
        return;
    Impl->System.SetGravity(gravity);
    JPH::BodyIDVector bodies;
    Impl->System.GetBodies(bodies);
    Impl->System.GetBodyInterface().ActivateBodies(bodies.data(), static_cast<int>(bodies.size()));
}

float PhysicsWorld::GetGravityScale(PhysicsBodyId id) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    return bodies.GetGravityFactor(ToJph(id));
}

void PhysicsWorld::SetGravityScale(PhysicsBodyId id, float scale)
{
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    bodies.SetGravityFactor(ToJph(id), scale);
}

bool PhysicsWorld::IsBodyActive(PhysicsBodyId id) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    return bodies.IsActive(ToJph(id));
}

void PhysicsWorld::WakeBody(PhysicsBodyId id)
{
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    bodies.ActivateBody(ToJph(id));
}

void PhysicsWorld::ApplyImpulse(PhysicsBodyId id, const Vec3d& impulse)
{
    Impl->System.GetBodyInterface().AddImpulse(ToJph(id), ToJph(impulse));
}

void PhysicsWorld::ApplyImpulseAt(PhysicsBodyId id, const Vec3d& impulse, const Vec3d& worldPoint)
{
    Impl->System.GetBodyInterface().AddImpulse(ToJph(id), ToJph(impulse), ToJphR(worldPoint));
}

void PhysicsWorld::ApplyAngularImpulse(PhysicsBodyId id, const Vec3d& angularImpulse)
{
    Impl->System.GetBodyInterface().AddAngularImpulse(ToJph(id), ToJph(angularImpulse));
}

BodyMassProperties PhysicsWorld::GetMassProperties(PhysicsBodyId id) const
{
    const JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), ToJph(id));
    if (!lock.Succeeded())
        return BodyMassProperties{};
    const JPH::Body& body = lock.GetBody();
    BodyMassProperties properties;
    properties.CenterOfMass = FromJphR(body.GetCenterOfMassPosition());
    if (!body.IsDynamic())
        return properties;
    properties.InverseMass = body.GetMotionProperties()->GetInverseMass();
    properties.Mass = properties.InverseMass > 0.0f ? 1.0f / properties.InverseMass : 0.0f;
    properties.InverseInertia = FromJph3x3(body.GetInverseInertia());
    return properties;
}

void PhysicsWorld::SetMotionQuality(PhysicsBodyId id, BodyMotionQuality quality)
{
    Impl->System.GetBodyInterface().SetMotionQuality(ToJph(id), ToJph(quality));
}

BodyMotionQuality PhysicsWorld::GetMotionQuality(PhysicsBodyId id) const
{
    return FromJph(Impl->System.GetBodyInterface().GetMotionQuality(ToJph(id)));
}

void PhysicsWorld::SetFriction(PhysicsBodyId id, float friction)
{
    Impl->System.GetBodyInterface().SetFriction(ToJph(id), AtLeastZero(friction));
}

float PhysicsWorld::GetFriction(PhysicsBodyId id) const
{
    return Impl->System.GetBodyInterface().GetFriction(ToJph(id));
}

void PhysicsWorld::SetRestitution(PhysicsBodyId id, float restitution)
{
    Impl->System.GetBodyInterface().SetRestitution(ToJph(id), restitution);
}

float PhysicsWorld::GetRestitution(PhysicsBodyId id) const
{
    return Impl->System.GetBodyInterface().GetRestitution(ToJph(id));
}

void PhysicsWorld::SetReportsContacts(PhysicsBodyId id, bool reports)
{
    if (Impl->System.GetBodyInterface().IsAdded(ToJph(id)))
        Impl->Contacts.SetReports(id, reports);
}

bool PhysicsWorld::ReportsContacts(PhysicsBodyId id) const
{
    return Impl->Contacts.Reports(id);
}

std::span<const ContactEvent> PhysicsWorld::ContactEvents() const
{
    return Impl->Contacts.Events();
}

void PhysicsWorld::SetContactPredicate(ContactPredicate predicate)
{
    Impl->Contacts.SetPredicate(std::move(predicate));
}

void PhysicsWorld::ExcludePair(PhysicsBodyId a, PhysicsBodyId b)
{
    if (Impl->PairFilters.Exclude(a, b))
        WakePair(*Impl, a, b);
}

void PhysicsWorld::IncludePair(PhysicsBodyId a, PhysicsBodyId b)
{
    if (Impl->PairFilters.Include(a, b))
        WakePair(*Impl, a, b);
}

bool PhysicsWorld::IsPairExcluded(PhysicsBodyId a, PhysicsBodyId b) const
{
    return Impl->PairFilters.Excludes(a, b);
}

void PhysicsWorld::SetBodyStaticCollision(PhysicsBodyId id, StaticCollisionSource source)
{
    if (Impl->PairFilters.SetStaticCollision(id, source))
        WakeBody(id);
}

StaticCollisionSource PhysicsWorld::GetBodyStaticCollision(PhysicsBodyId id) const
{
    return Impl->PairFilters.StaticCollisionOf(id);
}

CollisionFilter PhysicsWorld::GetCollisionFilter(PhysicsBodyId id) const
{
    const JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), ToJph(id));
    return lock.Succeeded() ? CollisionOf(lock.GetBody().GetCollisionGroup()) : CollisionFilter{};
}

PhysicsConstraintId PhysicsWorld::AddFixedConstraint(PhysicsBodyId a, PhysicsBodyId b, const BodyTransform& bInA)
{
    JPH::Ref<JPH::Constraint> joint;
    {
        const JPH::BodyID ids[] = { ToJph(a), ToJph(b) };
        const JPH::BodyLockMultiWrite lock(Impl->System.GetBodyLockInterface(), ids, 2);
        JPH::Body* first = lock.GetBody(0);
        JPH::Body* second = lock.GetBody(1);
        // Solved in the order made: the backend's own order changes when a joint is removed.
        if (first != nullptr && second != nullptr && first != second && (first->IsDynamic() || second->IsDynamic()))
            joint = MakeFixedJoint(*first, *second, bInA, Impl->JointsMade++);
    }
    if (joint == nullptr)
    {
        assert(false && "AddFixedConstraint: needs two different live bodies, at least one of them dynamic");
        return PhysicsConstraintId{};
    }
    Impl->System.AddConstraint(joint);
    WakePair(*Impl, a, b);
    return HoldConstraint(*Impl, FixedJoint{ .First = a, .Second = b, .Joint = joint });
}

PhysicsConstraintId PhysicsWorld::AddDrivenPoseConstraint(const DrivenPoseConstraintDesc& desc)
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    if (!desc.Follower.IsValid() || !bodies.IsAdded(ToJph(desc.Follower))
        || bodies.GetMotionType(ToJph(desc.Follower)) != JPH::EMotionType::Dynamic)
    {
        assert(false && "AddDrivenPoseConstraint: follower must be a live dynamic body");
        return PhysicsConstraintId{};
    }

    const bool supported =
        desc.LinearDrive.Response == PoseDriveResponse::Locked
        && desc.AngularDrive.Response == PoseDriveResponse::Locked
        && std::isinf(desc.LinearDrive.MaxForce)
        && std::isinf(desc.AngularDrive.MaxTorque);
    if (!supported)
    {
        assert(false && "AddDrivenPoseConstraint: spring and force/torque limits require P3");
        return PhysicsConstraintId{};
    }

    return HoldConstraint(*Impl, DrivenPose{
                                     .Follower = desc.Follower,
                                     .FollowerLocalFrame = desc.FollowerLocalFrame,
                                     .LinearDrive = desc.LinearDrive,
                                     .AngularDrive = desc.AngularDrive,
                                     .UserData = desc.UserData,
                                 });
}

void PhysicsWorld::RemoveConstraint(PhysicsConstraintId id)
{
    if (IsConstraintValid(id))
        ReleaseConstraint(*Impl, id.Index);
}

bool PhysicsWorld::IsConstraintValid(PhysicsConstraintId id) const
{
    return id.IsValid() && id.Index < Impl->Constraints.size()
        && !std::holds_alternative<std::monostate>(Impl->Constraints[id.Index].Held)
        && Impl->Constraints[id.Index].Generation == id.Generation;
}

void PhysicsWorld::SetDrivenPoseTarget(PhysicsConstraintId id, const DrivenPoseTarget& target)
{
    if (!IsConstraintValid(id))
        return;
    if (DrivenPose* driven = std::get_if<DrivenPose>(&Impl->Constraints[id.Index].Held))
    {
        driven->Target = target;
        driven->Refreshed = true;
    }
}

PhysicsConstraintTelemetry PhysicsWorld::GetConstraintTelemetry(PhysicsConstraintId id) const
{
    if (!IsConstraintValid(id))
        return PhysicsConstraintTelemetry{};
    const DrivenPose* driven = std::get_if<DrivenPose>(&Impl->Constraints[id.Index].Held);
    return driven != nullptr ? driven->Telemetry : PhysicsConstraintTelemetry{};
}

uint32_t PhysicsWorld::ConstraintCount() const
{
    return Impl->AliveConstraints;
}

uint64_t PhysicsWorld::StaleRefreshCount() const
{
    return Impl->StaleRefreshes;
}

uint64_t PhysicsWorld::GetUserData(PhysicsBodyId id) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    return bodies.GetUserData(ToJph(id));
}

uint32_t PhysicsWorld::BodyCount() const
{
    return Impl->System.GetNumBodies();
}

namespace
{
class StaticLayerOnly final : public JPH::ObjectLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return layer == PhysicsObjectLayers::Static; }
};

class SolidBodiesOnly final : public JPH::BodyFilter
{
public:
    bool ShouldCollideLocked(const JPH::Body& body) const override { return !body.IsSensor(); }
};
} // namespace

void PhysicsWorld::TrackStaticChanges(bool track)
{
    Impl->TrackingStaticChanges = track;
    if (!track)
        Impl->StaticChanges.clear();
}

std::vector<Aabb3d> PhysicsWorld::TakeStaticChanges()
{
    return std::exchange(Impl->StaticChanges, {});
}

void PhysicsWorld::CollectStaticTriangles(const Aabb3d& box, SourcedTriangles& out) const
{
    const JPH::AABox region(ToJph(box.Min), ToJph(box.Max));
    JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> shapes;
    Impl->System.GetNarrowPhaseQuery().CollectTransformedShapes(region, shapes, {}, StaticLayerOnly{},
                                                                SolidBodiesOnly{});
    constexpr int batch = JPH::Shape::cGetTrianglesMinTrianglesRequested;
    JPH::Float3 corners[batch * 3];
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    for (const JPH::TransformedShape& shape : shapes.mHits)
    {
        const TriangleSource source{ .Entity = UnpackEntity(bodies.GetUserData(shape.mBodyID)) };
        JPH::Shape::GetTrianglesContext context;
        shape.GetTrianglesStart(context, region, JPH::RVec3::sZero());
        for (int found = shape.GetTrianglesNext(context, batch, corners); found > 0;
             found = shape.GetTrianglesNext(context, batch, corners))
        {
            for (int corner = 0; corner < found * 3; ++corner)
                out.Corners.emplace_back(corners[corner].x, corners[corner].y, corners[corner].z);
            out.Sources.insert(out.Sources.end(), static_cast<std::size_t>(found), source);
        }
    }
}
