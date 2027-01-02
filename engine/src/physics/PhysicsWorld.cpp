#include <physics/PhysicsWorld.h>

#include "CollisionShapeCacheImpl.h"
#include "DescriptionFaults.h"
#include "GroupFormation.h"
#include "JoltStartup.h"
#include "PhysicsWorldImpl.h"
#include "SensorShapeQuery.h"
#include "SurfaceMaterial.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/EActivation.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <Jolt/Physics/StateRecorderImpl.h>

#include <math/UnitRotation.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/RigidMapping.h>
#include <physics/CollisionShapeCache.h>
#include <physics/LinkPath.h>
#include <physics/RigidBodyBinding.h>

#include <cassert>
#include <algorithm>
#include <cmath>
#include <utility>

PhysicsBodyId PhysicsWorldImpl::CreateBody(const JPH::BodyCreationSettings& settings, JPH::EActivation activation)
{
    const PhysicsBodyId id = FromJph(System.GetBodyInterface().CreateAndAddBody(settings, activation));
    if (id.IsValid())
        PairFilters.NoteChannels(id);
    else
        ++CapacityFailures.BodiesRefused;
    return id;
}

PhysicsConstraintId PhysicsWorldImpl::HoldConstraint(JPH::Constraint& backend, uint32_t priority,
                                                     HeldConstraint constraint)
{
    backend.SetConstraintPriority(priority);
    System.AddConstraint(&backend);
    uint32_t index = static_cast<uint32_t>(Constraints.size());
    if (FreeConstraintSlots.empty())
    {
        Constraints.emplace_back();
    }
    else
    {
        index = FreeConstraintSlots.back();
        FreeConstraintSlots.pop_back();
    }
    ConstraintSlot& slot = Constraints[index];
    slot.Held = std::move(constraint);
    ++AliveConstraints;
    return PhysicsConstraintId{ index, slot.Generation };
}

void PhysicsWorldImpl::ReleaseConstraint(uint32_t index)
{
    ConstraintSlot& slot = Constraints[index];
    if (const DrivenPose* driven = std::get_if<DrivenPose>(&slot.Held))
    {
        Breaker.Forget(*driven->Backend);
        System.RemoveConstraint(driven->Backend);
        System.GetBodyInterface().ActivateBody(ToJph(driven->Follower));
    }
    if (const Joint* joint = std::get_if<Joint>(&slot.Held))
    {
        Breaker.Forget(*joint->Backend);
        System.RemoveConstraint(joint->Backend);
        WakePair(joint->A, joint->B);
    }
    if (const JPH::Ref<DrivenVehicle>* vehicle = std::get_if<JPH::Ref<DrivenVehicle>>(&slot.Held))
    {
        System.RemoveStepListener(*vehicle);
        System.RemoveConstraint(*vehicle);
        System.GetBodyInterface().SetShape((*vehicle)->GetVehicleBody()->GetID(), (*vehicle)->ChassisShape(), false,
                                           JPH::EActivation::DontActivate);
        System.GetBodyInterface().ActivateBody((*vehicle)->GetVehicleBody()->GetID());
    }
    slot.Held = std::monostate{};
    ++slot.Generation;
    FreeConstraintSlots.push_back(index);
    --AliveConstraints;
}

// In id order, so what the step does next does not depend on which was named first.
void PhysicsWorldImpl::WakePair(PhysicsBodyId a, PhysicsBodyId b)
{
    JPH::BodyInterface& bodies = System.GetBodyInterface();
    bodies.ActivateBody(ToJph(PhysicsBodyId{ std::min(a.Value, b.Value) }));
    bodies.ActivateBody(ToJph(PhysicsBodyId{ std::max(a.Value, b.Value) }));
}

// The body itself for an image, which has nothing to wake.
void PhysicsWorldImpl::Wake(std::span<const JPH::BodyID> bodies)
{
    for (const JPH::BodyID body : bodies)
        System.GetBodyInterface().ActivateBody(ToJph(Images.RealBody(FromJph(body))));
}

std::span<const JPH::BodyID> PhysicsWorldImpl::BodiesInBox(const JPH::AABox& box, const JPH::ObjectLayerFilter& layers)
{
    InBox.Reset();
    System.GetBroadPhaseQuery().CollideAABox(box, InBox, {}, layers);
    return { InBox.mHits.data(), InBox.mHits.size() };
}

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
    CombineBySurface(Impl->System);
    Impl->Poses.MaxClosingSpeed = config.MaxDriveClosingSpeed;
    Impl->Poses.MaxClosingAngularSpeed = config.MaxDriveClosingAngularSpeed;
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

const PhysicsCapacityFailures& PhysicsWorld::GetCapacityFailures() const
{
    return Impl->CapacityFailures;
}

namespace
{
// The backend scales the last step's impulses by how long that step was, and drops them when there was none,
// with those a vehicle was restored with. It takes that length only as a state of its own.
void TakeUpImpulsesFromTheStart(JPH::PhysicsSystem& system, float stepSeconds)
{
    static_assert(kStreamsAreKnown, "read PhysicsSystem::RestoreState again");
    JPH::StateRecorderImpl state;
    state.Write(JPH::EStateRecorderState::Global);
    state.Write(stepSeconds);
    state.Write(system.GetGravity());
    system.RestoreState(state);
}
} // namespace

void PhysicsWorld::Step(float dt, int collisionSteps)
{
    if (dt > 0.0f && !std::exchange(Impl->HasStepped, true))
        TakeUpImpulsesFromTheStart(Impl->System, dt / static_cast<float>(collisionSteps));
    Impl->CharacterBlows.clear();
    Impl->Characters.BeginStep();
    Impl->LastStepSeconds = dt;
    DriveConstraints(dt);
    Impl->LinkContacts.BeforeStep(dt, collisionSteps);
    Impl->Contacts.BeginStep(dt / static_cast<float>(collisionSteps));
    Impl->Breaker.BeginStep(Impl->System);
    // The backend drops what it was pushed with only in a step that takes time, and what wakes above is awake by here.
    if (dt > 0.0f)
        Impl->Gravities.PushThoseWithOwnUp();
    if (Impl->System.Update(dt, collisionSteps, &Impl->Temp, &Impl->Jobs) != JPH::EPhysicsUpdateError::None)
        ++Impl->CapacityFailures.OverflowedSteps;
    Impl->LinkContacts.AfterStep();
    Impl->Contacts.EndStep();
    Impl->Breaker.EndStep(Impl->System);
    Impl->Poses.EndStep(Impl->System, Impl->Breaker);
    Impl->Images.Update();
    for (const BrokenConstraint& broken : Impl->Breaker.Broken())
        Impl->ReleaseConstraint(broken.Constraint.Index);
}

namespace
{
BodyInOpening FromTheOtherEnd(const BodyInOpening& opening)
{
    return { .Body = opening.Body,
             .At = OtherEnd(opening.At),
             .Entry = opening.Exit.Frame,
             .Exit = { .Frame = opening.Entry, .Mapping = InverseRigidMapping(opening.Exit.Mapping) } };
}

void SnapToTarget(PhysicsWorld& world, JPH::BodyInterface& bodies, DrivenPose& driven)
{
    const BodyTransform& frame = driven.Target.WorldFrame;
    const Quatf rotation = (frame.Rotation * driven.FollowerLocalFrame.Rotation.Inverse()).Normalized();
    const Vec3d toFrame = rotation.RotateVector(driven.FollowerLocalFrame.Position);
    const GroupFormation formation(world, driven.Follower);
    world.TeleportBody(driven.Follower, frame.Position - toFrame, rotation);

    const JPH::BodyID follower = ToJph(driven.Follower);
    const Vec3d centreToFrame = frame.Position - FromJphR(bodies.GetCenterOfMassPosition(follower));
    const Vec3d velocity = driven.Target.LinearVelocity - driven.Target.AngularVelocity.Cross(centreToFrame);
    bodies.SetLinearAndAngularVelocity(follower, ToJph(velocity), ToJph(driven.Target.AngularVelocity));
    formation.GoTo(world);
}
} // namespace

// Gives the step's driver every driven pose with a target, snaps the teleported ones, and sets the
// joints' motors for the step.
void PhysicsWorld::DriveConstraints(float dt)
{
    if (dt <= 0.0f)
        return;
    for (ConstraintSlot& slot : Impl->Constraints)
    {
        if (Joint* const joint = std::get_if<Joint>(&slot.Held))
            StepMotorSpeed(*joint, dt);
        DrivenPose* const driven = std::get_if<DrivenPose>(&slot.Held);
        if (driven == nullptr)
            continue;
        assert(driven->Refreshed && "Driven pose constraint not refreshed since the last step: "
                                    "orchestration must SetDrivenPoseTarget every step.");
        driven->Backend->SetEnabled(driven->Refreshed);
        if (!std::exchange(driven->Refreshed, false))
        {
            ++Impl->StaleRefreshes;
            driven->Telemetry = {};
            continue;
        }
        if (driven->Target.Teleported)
            SnapToTarget(*this, Impl->System.GetBodyInterface(), *driven);
        Impl->Poses.Drive(*driven);
    }
    Impl->Poses.BeginStep(Impl->System, dt);
}

namespace
{
void RecordStaticChange(PhysicsWorldImpl& impl, const JPH::AABox& bounds)
{
    if (!impl.TrackingStaticChanges)
        return;
    const Aabb3d box = FromJph(bounds);
    if (impl.StaticChanges.size() < PhysicsWorld::MaxStaticChangeBoxes)
        impl.StaticChanges.push_back(box);
    else
        impl.StaticChanges.back().ExpandToInclude(box);
}

bool Constrains(const ConstraintSlot& slot, PhysicsBodyId body)
{
    if (const DrivenPose* driven = std::get_if<DrivenPose>(&slot.Held))
        return driven->Follower == body;
    if (const JPH::Ref<DrivenVehicle>* vehicle = std::get_if<JPH::Ref<DrivenVehicle>>(&slot.Held))
        return ChassisOf(**vehicle) == body;
    const Joint* joint = std::get_if<Joint>(&slot.Held);
    return joint != nullptr && (joint->A == body || joint->B == body);
}

// The chassis of a vehicle may be well clear of what holds its wheels up.
void AddChassisStandingOn(const PhysicsWorldImpl& impl, PhysicsBodyId body, std::vector<PhysicsBodyId>& standing)
{
    for (const ConstraintSlot& slot : impl.Constraints)
        if (const auto* const vehicle = std::get_if<JPH::Ref<DrivenVehicle>>(&slot.Held))
            if ((*vehicle)->StandsOn(ToJph(body)))
                standing.push_back(ChassisOf(**vehicle));
}

// What may rest on a body, and would hang in the air if it went and nothing woke it.
struct Resting
{
    std::vector<PhysicsBodyId> Named{}; // those that named it as their set, and vehicles whose wheels are on it
    std::optional<JPH::AABox> Within{};
};

void WakeWithin(PhysicsWorldImpl& impl, JPH::AABox bounds)
{
    bounds.ExpandBy(JPH::Vec3::sReplicate(0.1f));
    impl.Wake(impl.BodiesInBox(bounds, JPH::ObjectLayerFilter{}));
}

void Wake(PhysicsWorldImpl& impl, const Resting& resting)
{
    for (const PhysicsBodyId body : resting.Named)
        impl.System.GetBodyInterface().ActivateBody(ToJph(body));
    if (resting.Within)
        WakeWithin(impl, *resting.Within);
}

// Where what rests on it may be. None for what nothing in the step can rest on, and for a local collision set, whose
// bodies are known by naming it.
std::optional<JPH::AABox> SolidBounds(const PhysicsWorldImpl& impl, PhysicsBodyId id)
{
    const JPH::BodyLockRead lock(impl.System.GetBodyLockInterface(), ToJph(id));
    if (!lock.Succeeded() || lock.GetBody().IsSensor())
        return std::nullopt;
    const JPH::ObjectLayer layer = lock.GetBody().GetObjectLayer();
    if (layer == PhysicsObjectLayers::LocalCollision || IsPassedByMovingBodies(layer))
        return std::nullopt;
    return lock.GetBody().GetWorldSpaceBounds();
}

Resting RestingOn(const PhysicsWorldImpl& impl, PhysicsBodyId id)
{
    Resting resting{ .Named = impl.PairFilters.BodiesNaming(id), .Within = SolidBounds(impl, id) };
    if (resting.Within)
        AddChassisStandingOn(impl, id, resting.Named);
    return resting;
}

// A negative friction or speed limit is meaningless to the backend.
float AtLeastZero(float value)
{
    return std::max(value, 0.0f);
}

// Null when it has none.
JPH::ShapeRefC ShapeOf(const BodyDesc& desc, const CollisionShapeCache* cache)
{
    const bool isCooked = desc.MeshShape.IsValid() && cache != nullptr;
    return isCooked ? cache->Internal().Resolve(desc.MeshShape) : BuildShape(desc.Shape);
}

JPH::ShapeRefC WithCenterOfMass(const BodyDesc& desc, const JPH::ShapeRefC& shape)
{
    if (desc.Motion != BodyMotion::Dynamic || desc.CenterOfMassOffset == Vec3d::Zero())
        return shape;
    return new JPH::OffsetCenterOfMassShape(shape, ToJph(desc.CenterOfMassOffset));
}

// Whether the backend drops, for this body, contacts on the edges of faces it already touches. At a flat
// seam it otherwise straightens the normal but leaves the contact ahead of a body that rolls toward it, whose
// spin then lifts it. Not for a box: it meets an inner corner at the very edge, where the next wall's contact
// would be dropped as well.
bool DropsSeamContacts(const BodyDesc& desc, const JPH::Shape& shape)
{
    const JPH::EShapeSubType kind = shape.GetSubType();
    const bool round = kind == JPH::EShapeSubType::Sphere || kind == JPH::EShapeSubType::Capsule;
    return round && desc.Motion == BodyMotion::Dynamic && !desc.IsTrigger;
}
// What the world keeps of a body beside the backend, until RemoveBody.
void NoteBody(PhysicsWorldImpl& world, const BodyDesc& desc, PhysicsBodyId id)
{
    if (desc.ReportsContacts)
        world.Contacts.SetReports(id, true);
    if (desc.IsTrigger && desc.Layer == CollisionLayer::Trigger)
        ++world.SensorCount;
    if (desc.Layer == CollisionLayer::LocalCollision)
        world.PairFilters.AddLocalSet(id, desc.Opening);
    if (desc.Motion != BodyMotion::Static && !desc.IsTrigger)
        world.SensorActivators.push_back({ id, desc.Position });
    if (!desc.TriangleSources.empty())
        world.TriangleSources.emplace(
            id.Value, std::vector<TriangleSource>(desc.TriangleSources.begin(), desc.TriangleSources.end()));
    if (desc.IsFollowed)
        world.Followed.insert(id);
    if (desc.Up != Vec3d::Up())
        world.Gravities.Set(id, desc.GravityScale, desc.Up);
    if (desc.SurfaceKind.IsValid())
        world.SurfaceKinds.emplace(id.Value, desc.SurfaceKind);
    if (desc.Layer == CollisionLayer::Static && !desc.IsTrigger)
    {
        const JPH::BodyLockRead lock(world.System.GetBodyLockInterface(), ToJph(id));
        if (lock.Succeeded())
            RecordStaticChange(world, lock.GetBody().GetWorldSpaceBounds());
    }
}
} // namespace

PhysicsBodyId PhysicsWorld::AddBody(const BodyDesc& desc)
{
    const JPH::ShapeRefC shape = ShapeOf(desc, ShapeCache);
    if (shape == nullptr)
        return PhysicsBodyId{};

    JPH::BodyCreationSettings settings(
        WithCenterOfMass(desc, shape),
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
    settings.mEnhancedInternalEdgeRemoval = DropsSeamContacts(desc, *shape);
    settings.mCollisionGroup = GroupOf(
        desc.Collision.value_or(desc.IsTrigger ? DefaultSensorFilter(desc.Motion) : DefaultCollisionFilter(desc.Motion)));
    if (desc.Motion == BodyMotion::Dynamic && desc.Mass > 0.0f)
    {
        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = desc.Mass;
    }

    const JPH::EActivation activation = desc.Motion == BodyMotion::Static || desc.StartAsleep
        ? JPH::EActivation::DontActivate
        : JPH::EActivation::Activate;

    const PhysicsBodyId id = Impl->CreateBody(settings, activation);
    if (id.IsValid())
        NoteBody(*Impl, desc, id);
    return id;
}

void PhysicsWorld::RemoveBody(PhysicsBodyId id)
{
    if (!id.IsValid())
        return;

    std::erase_if(Impl->SensorActivators, [id](const auto& activator) { return activator.Body == id; });

    for (uint32_t i = 0; i < Impl->Constraints.size(); ++i)
        if (Constrains(Impl->Constraints[i], id))
            Impl->ReleaseConstraint(i);
    Impl->LinkContacts.Forget(id);
    std::erase_if(Impl->InOpenings, [id](const BodyInOpening& opening) { return opening.Body == id; });
    Impl->Images.RemoveOf(id);
    const Resting resting = RestingOn(*Impl, id);
    Impl->PairFilters.Forget(id);

    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    const JPH::BodyID bid = ToJph(id);

    {
        JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), bid);
        if (lock.Succeeded())
        {
            if (lock.GetBody().IsSensor()
                && lock.GetBody().GetObjectLayer() == PhysicsObjectLayers::Trigger)
                --Impl->SensorCount;
            if (lock.GetBody().GetObjectLayer() == PhysicsObjectLayers::Static && !lock.GetBody().IsSensor())
                RecordStaticChange(*Impl, lock.GetBody().GetWorldSpaceBounds());
        }
    }

    bodies.RemoveBody(bid);
    bodies.DestroyBody(bid);
    Impl->TriangleSources.erase(id.Value);
    Impl->SurfaceKinds.erase(id.Value);
    Impl->Followed.erase(id);
    Impl->Gravities.Forget(id);
    Impl->Groups.Forget(id);
    Impl->PartsOfBodies.erase(id);
    Impl->Contacts.SetReports(id, false);
    Wake(*Impl, resting);
}

bool PhysicsWorld::IsHeld(PhysicsBodyId id) const
{
    const PhysicsBodyId leader = Impl->Groups.LeaderOf(id);
    const auto isOfGroup = [&](PhysicsBodyId body) { return Impl->Groups.LeaderOf(body) == leader; };
    return std::ranges::any_of(Impl->Constraints, [&](const ConstraintSlot& slot) {
        if (const DrivenPose* const driven = std::get_if<DrivenPose>(&slot.Held))
            return !driven->TargetFollowsThroughLinks && isOfGroup(driven->Follower);
        const Joint* const joint = std::get_if<Joint>(&slot.Held);
        return joint != nullptr && isOfGroup(joint->A) != isOfGroup(joint->B);
    });
}

BodyTransform PhysicsWorld::GetBodyTransform(PhysicsBodyId id) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    const JPH::BodyID bid = ToJph(id);
    return BodyTransform{ FromJphR(bodies.GetPosition(bid)), FromJph(bodies.GetRotation(bid)) };
}

void PhysicsWorld::SetBodyTransform(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation)
{
    const Resting resting = RestingOn(*Impl, id);
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    bodies.SetPositionAndRotation(ToJph(id), ToJphR(position), ToJph(rotation), JPH::EActivation::Activate);
    Wake(*Impl, resting);
    if (resting.Within)
        WakeWithin(*Impl, *SolidBounds(*Impl, id));
    Impl->Images.UpdateOf(id);
}

void PhysicsWorld::TeleportBody(PhysicsBodyId id, const Vec3d& position, const Quatf& rotation)
{
    SetBodyTransform(id, position, rotation);
    const auto activator = std::find_if(Impl->SensorActivators.begin(), Impl->SensorActivators.end(),
        [id](const auto& candidate) { return candidate.Body == id; });
    if (activator != Impl->SensorActivators.end())
        activator->PreviousPosition = position;
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    if (bodies.GetMotionType(ToJph(id)) == JPH::EMotionType::Kinematic)
    {
        bodies.SetLinearAndAngularVelocity(ToJph(id), JPH::Vec3::sZero(), JPH::Vec3::sZero());
        return;
    }
    // The motors push along the world's axes, which a link may have turned the body against.
    for (ConstraintSlot& slot : Impl->Constraints)
        if (DrivenPose* driven = std::get_if<DrivenPose>(&slot.Held); driven != nullptr && driven->Follower == id)
            driven->Backend->ResetWarmStart();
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

BodyMotionState PhysicsWorld::GetBodyMotion(PhysicsBodyId id) const
{
    return { .Pose = GetBodyTransform(id), .Linear = GetLinearVelocity(id), .Angular = GetAngularVelocity(id) };
}

void PhysicsWorld::StandBodyAt(PhysicsBodyId id, const BodyMotionState& state)
{
    JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    if (bodies.GetMotionType(ToJph(id)) != JPH::EMotionType::Kinematic)
        return;
    bodies.SetPositionAndRotation(ToJph(id), ToJphR(state.Pose.Position), ToJph(state.Pose.Rotation),
                                  JPH::EActivation::DontActivate);
    {
        // Through the body, as the interface wakes one it gives a velocity.
        const JPH::BodyLockWrite lock(Impl->System.GetBodyLockInterface(), ToJph(id));
        if (!lock.Succeeded())
            return;
        lock.GetBody().SetLinearVelocity(ToJph(state.Linear));
        lock.GetBody().SetAngularVelocity(ToJph(state.Angular));
    }
    Impl->Images.UpdateOf(id);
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
    Impl->Wake(bodies);
}

void PhysicsWorld::SetBodyGravity(PhysicsBodyId id, float scale, const Vec3d& up)
{
    Impl->Gravities.Set(id, scale, up);
}

float PhysicsWorld::GetGravityScale(PhysicsBodyId id) const
{
    return Impl->Gravities.ScaleOf(id);
}

Vec3d PhysicsWorld::GetUp(PhysicsBodyId id) const
{
    return Impl->Gravities.UpOf(id);
}

Vec3d PhysicsWorld::GetFallAcceleration(PhysicsBodyId id) const
{
    const JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), ToJph(id));
    return lock.Succeeded() ? FromJph(Impl->Gravities.AccelerationOf(lock.GetBody())) : Vec3d::Zero();
}

uint32_t PhysicsWorld::OwnUpCount() const
{
    return static_cast<uint32_t>(Impl->Gravities.OwnUpCount());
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

void PhysicsWorld::WakeBodiesNear(const Aabb3d& box)
{
    WakeWithin(*Impl, ToJph(box));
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

void PhysicsWorld::ApplyBuoyancy(PhysicsBodyId id, const FluidMedium& fluid, float buoyancy, float dt)
{
    const JPH::BodyLockWrite lock(Impl->System.GetBodyLockInterface(), ToJph(id));
    if (!lock.Succeeded())
        return;
    JPH::Body& body = lock.GetBody();
    // A shape that must be static is a surface with no inside to measure.
    if (!body.IsDynamic() || !body.IsActive() || body.GetShape()->MustBeStatic())
        return;
    // The backend lets drag change a body's speed by no more than that speed, so a still body would
    // never be carried. Seen from the fluid, the fluid is still and it is the body that moves.
    JPH::MotionProperties& motion = *body.GetMotionProperties();
    const JPH::Vec3 flow = ToJph(fluid.Flow);
    const Vec3d onSurface = fluid.Surface.Normal * -fluid.Surface.D;
    // The lift answers the body's own weight, so one gravity barely pulls is barely lifted. The backend multiplies it by
    // the body's factor once more.
    const JPH::Vec3 falling = Impl->Gravities.AccelerationOf(body);
    const float factor = motion.GetGravityFactor();
    motion.SetGravityFactor(1.0f);
    motion.SubLinearVelocityStep(flow);
    body.ApplyBuoyancyImpulse(ToJphR(onSurface), ToJph(fluid.Surface.Normal),
                              AtLeastZero(buoyancy * fluid.DensityScale), AtLeastZero(fluid.LinearDrag),
                              AtLeastZero(fluid.AngularDrag), JPH::Vec3::sZero(), falling, dt);
    motion.SetGravityFactor(factor);
    motion.AddLinearVelocityStep(flow);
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

Aabb3d PhysicsWorld::GetLocalBounds(PhysicsBodyId id) const
{
    const JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), ToJph(id));
    if (!lock.Succeeded())
        return Aabb3d::Empty();
    const JPH::Shape& shape = *lock.GetBody().GetShape();
    JPH::AABox bounds = shape.GetLocalBounds();
    bounds.Translate(shape.GetCenterOfMass());
    return FromJph(bounds);
}

Aabb3d PhysicsWorld::GetLocalReach(PhysicsBodyId id) const
{
    const Aabb3d bounds = GetLocalBounds(id);
    const DrivenVehicle* const vehicle = VehicleOn(*Impl, id);
    return vehicle != nullptr ? bounds.ExpandedToInclude(FromJph(vehicle->WheelReach())) : bounds;
}

Aabb3d PhysicsWorld::GetWorldBounds(PhysicsBodyId id) const
{
    const JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), ToJph(id));
    return lock.Succeeded() ? FromJph(lock.GetBody().GetWorldSpaceBounds()) : Aabb3d::Empty();
}

bool PhysicsWorld::AreWithin(PhysicsBodyId a, PhysicsBodyId b, float distance) const
{
    const JPH::BodyID ids[] = { ToJph(a), ToJph(b) };
    const JPH::BodyLockMultiRead lock(Impl->System.GetBodyLockInterface(), ids, 2);
    const JPH::Body* first = lock.GetBody(0);
    const JPH::Body* second = lock.GetBody(1);
    if (first == nullptr || second == nullptr)
        return false;
    JPH::CollideShapeSettings settings;
    settings.mMaxSeparationDistance = std::max(distance, 0.0f);
    const JPH::RMat44 from = first->GetCenterOfMassTransform();
    const JPH::RMat44 to = second->GetCenterOfMassTransform();
    const JPH::RVec3 base = from.GetTranslation();
    JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> met;
    JPH::CollisionDispatch::sCollideShapeVsShape(first->GetShape(), second->GetShape(), JPH::Vec3::sReplicate(1.0f),
                                                 JPH::Vec3::sReplicate(1.0f), from.PostTranslated(-base).ToMat44(),
                                                 to.PostTranslated(-base).ToMat44(), {}, {}, settings, met);
    return met.HadHit();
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

std::span<const CharacterBlow> PhysicsWorld::CharacterBlows() const
{
    return Impl->CharacterBlows;
}

void PhysicsWorld::SetContactPredicate(ContactPredicate predicate)
{
    Impl->Contacts.SetPredicate(std::move(predicate));
}

void PhysicsWorld::ExcludePair(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by)
{
    if (Impl->PairFilters.Exclude(a, b, by))
        Impl->WakePair(a, b);
}

void PhysicsWorld::IncludePair(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by)
{
    if (Impl->PairFilters.Include(a, b, by))
        Impl->WakePair(a, b);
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

void PhysicsWorld::SetBodiesInOpenings(std::span<const BodyInOpening> bodies)
{
    Impl->InOpenings.assign(bodies.begin(), bodies.end());
}

void PhysicsWorld::BodyCameThrough(PhysicsBodyId id)
{
    const auto opening = std::ranges::find(Impl->InOpenings, id, &BodyInOpening::Body);
    if (opening == Impl->InOpenings.end())
        return;
    *opening = FromTheOtherEnd(*opening);
    Impl->Images.UpdateOf(id);
}

uint32_t PhysicsWorld::LinkContactCount() const
{
    return static_cast<uint32_t>(Impl->LinkContacts.Count());
}

uint32_t PhysicsWorld::LinkImageCount() const
{
    return static_cast<uint32_t>(Impl->Images.Count());
}

CollisionFilter PhysicsWorld::GetCollisionFilter(PhysicsBodyId id) const
{
    const JPH::BodyLockRead lock(Impl->System.GetBodyLockInterface(), ToJph(id));
    return lock.Succeeded() ? CollisionOf(lock.GetBody().GetCollisionGroup()) : CollisionFilter{};
}

void PhysicsWorld::SetCollisionFilter(PhysicsBodyId id, CollisionFilter collision)
{
    if (!Impl->PairFilters.SetChannels(id, collision))
        return;
    Impl->Images.UpdateOf(id);
    Wake(*Impl, RestingOn(*Impl, id));
}

uint32_t PhysicsWorld::PairFilterCount() const
{
    return static_cast<uint32_t>(Impl->PairFilters.Count());
}

namespace
{
template <typename Drive>
bool IsUsable(const Drive& drive, float most)
{
    const bool springs = drive.Response == PoseDriveResponse::Spring;
    return most >= 0.0f
        && (!springs || IsUsableSpring(drive.FrequencyHz, drive.DampingRatio));
}
} // namespace

PhysicsConstraintId PhysicsWorld::AddDrivenPoseConstraint(const DrivenPoseConstraintDesc& desc)
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    if (!desc.Follower.IsValid() || !bodies.IsAdded(ToJph(desc.Follower))
        || bodies.GetMotionType(ToJph(desc.Follower)) != JPH::EMotionType::Dynamic)
    {
        assert(false && "AddDrivenPoseConstraint: follower must be a live dynamic body");
        return PhysicsConstraintId{};
    }

    if (!IsUsable(desc.LinearDrive, desc.LinearDrive.MaxForce)
        || !IsUsable(desc.AngularDrive, desc.AngularDrive.MaxTorque))
    {
        assert(false && "AddDrivenPoseConstraint: a spring needs a frequency above zero, and a limit is zero or more");
        return PhysicsConstraintId{};
    }

    DrivenPose driven{ .Follower = desc.Follower,
                       .FollowerLocalFrame = desc.FollowerLocalFrame,
                       .LinearResponse = desc.LinearDrive.Response,
                       .AngularResponse = desc.AngularDrive.Response,
                       .MaxForce = desc.LinearDrive.MaxForce,
                       .MaxTorque = desc.AngularDrive.MaxTorque,
                       .UserData = desc.UserData,
                       .TargetFollowsThroughLinks = desc.TargetFollowsThroughLinks };
    {
        JPH::BodyLockWrite lock(Impl->System.GetBodyLockInterface(), ToJph(desc.Follower));
        PoseDriver::Realize(driven, desc, lock.GetBody(), bodies);
    }
    const JPH::Ref<JPH::SixDOFConstraint> backend = driven.Backend;
    Impl->Breaker.Measure(*backend);
    WakeBody(desc.Follower);
    return Impl->HoldConstraint(*backend, kFirstPosePriority + Impl->PosesMade++, std::move(driven));
}

void PhysicsWorld::RemoveConstraint(PhysicsConstraintId id)
{
    if (IsConstraintValid(id))
        Impl->ReleaseConstraint(id.Index);
}

bool PhysicsWorld::IsConstraintValid(PhysicsConstraintId id) const
{
    return id.IsValid() && id.Index < Impl->Constraints.size()
        && !std::holds_alternative<std::monostate>(Impl->Constraints[id.Index].Held)
        && Impl->Constraints[id.Index].Generation == id.Generation;
}

void PhysicsWorld::SetDrivenPoseTarget(PhysicsConstraintId id, const DrivenPoseTarget& target)
{
    assert(IsUnitLength(target.LimitAxes) && "a limit is along the axes a turn of length one makes of the World's");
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
    return Impl->System.GetNumBodies() - LinkImageCount();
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

bool PhysicsWorld::IsFollowed(PhysicsBodyId id) const
{
    return Impl->Followed.contains(id);
}

void PhysicsWorld::CollectLooseBodies(const Aabb3d& box, std::vector<PhysicsBodyId>& out)
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    const JPH::AABox region = ToJph(box);
    const MovingLayersOnly moving;
    for (const JPH::BodyID id : Impl->BodiesInBox(region, moving))
        if (bodies.GetMotionType(id) == JPH::EMotionType::Dynamic || IsFollowed(FromJph(id)))
            out.push_back(FromJph(id));
}

void PhysicsWorld::CollectStaticTriangles(const Aabb3d& box, const Vec3d& origin, SourcedTriangles& out) const
{
    const JPH::AABox region = ToJph(box);
    JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> shapes;
    Impl->System.GetNarrowPhaseQuery().CollectTransformedShapes(region, shapes, {}, StaticLayerOnly{},
                                                                SolidBodiesOnly{});
    constexpr int batch = JPH::Shape::cGetTrianglesMinTrianglesRequested;
    JPH::Float3 corners[batch * 3];
    const JPH::PhysicsMaterial* materials[batch];
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    for (const JPH::TransformedShape& shape : shapes.mHits)
    {
        const EntityId entity = UnpackEntity(bodies.GetUserData(shape.mBodyID));
        const auto kind = Impl->SurfaceKinds.find(shape.mBodyID.GetIndexAndSequenceNumber());
        const BodySurface ofBody{ .Friction = bodies.GetFriction(shape.mBodyID),
                                  .Restitution = bodies.GetRestitution(shape.mBodyID),
                                  .Kind = kind != Impl->SurfaceKinds.end() ? kind->second : GameplayTagId{} };
        JPH::Shape::GetTrianglesContext context;
        shape.GetTrianglesStart(context, region, ToJph(origin));
        for (int found = shape.GetTrianglesNext(context, batch, corners, materials); found > 0;
             found = shape.GetTrianglesNext(context, batch, corners, materials))
        {
            for (int corner = 0; corner < found * 3; ++corner)
                out.Corners.emplace_back(corners[corner].x, corners[corner].y, corners[corner].z);
            for (int triangle = 0; triangle < found; ++triangle)
                out.Sources.push_back({ .Entity = entity, .Surface = SurfaceOf(materials[triangle], ofBody) });
        }
    }
}
