#pragma once

// Internal Jolt-side header. Completes PhysicsWorld's PIMPL and holds the one
// Jolt instance plus the scaffolding it cannot exist without. Shared by every
// physics .cpp (world, scene, queries, character); never included by a public
// engine header, so no JPH type ever leaks to gameplay or ECS.

#include <physics/PhysicsWorld.h>
#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <cfloat>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

#include <math/Mat.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsConstraintTypes.h>
#include <physics/PhysicsTypes.h>
#include "BodyContactListener.h"
#include "BodyPairFilters.h"
#include "CharacterBodies.h"
#include "DrivenVehicle.h"
#include "JointBreaker.h"
#include "LinkContactFinder.h"
#include "LinkImages.h"
#include "PhysicsLayers.h"
#include "PoseDriver.h"
#include "PosedParts.h"

// 16 MB of scratch for one Update. Ample for room-scale zones; the allocator
// asserts rather than grows, which would surface here as a clear failure.
inline constexpr unsigned int kPhysicsTempAllocatorBytes = 16u * 1024u * 1024u;

// Grows when a box holds more than these.
inline constexpr std::size_t kInBoxAtFirst = 256;

// The version whose state streams are written and read by hand here.
inline constexpr bool kStreamsAreKnown =
    JPH_VERSION_MAJOR == 5 && JPH_VERSION_MINOR == 5 && JPH_VERSION_PATCH == 0;

// An end that is the world has no body here.
struct Joint
{
    PhysicsBodyId A;
    PhysicsBodyId B;
    JPH::Ref<JPH::TwoBodyConstraint> Backend;
    std::optional<JointMotor> Motor; // on the joints that have one
    float MotorSpeed = 0.0f;         // what the last step drove it at
};

// Before each step of `dt` seconds: a motor driven at a velocity comes up to it, and stops at its joint's limits.
void StepMotorSpeed(Joint& joint, float dt);

// Nothing while the slot is free.
using HeldConstraint = std::variant<std::monostate, DrivenPose, Joint, JPH::Ref<DrivenVehicle>>;

struct ConstraintSlot
{
    uint32_t Generation = 1; // bumped at release; stale handles never resolve
    HeldConstraint Held;
};

// Solved in the order made, as the backend's own order changes when one is removed, and kind by kind, so
// that a joint has the last word over the wheels of what it ties, a driven pose over both and what two bodies
// touch through a link over all three, as the backend solves its own contacts last.
inline constexpr uint32_t kFirstVehiclePriority = 0;
inline constexpr uint32_t kFirstJointPriority = 1u << 30;
inline constexpr uint32_t kFirstPosePriority = 1u << 31;
inline constexpr uint32_t kFirstLinkContactPriority = 3u << 30;

struct PhysicsWorldImpl
{
    struct SensorActivator
    {
        PhysicsBodyId Body;
        Vec3d PreviousPosition;
    };

    std::vector<SensorActivator> SensorActivators;
    uint32_t SensorCount = 0;
    JPH::TempAllocatorImpl Temp;
    JPH::JobSystemSingleThreaded Jobs;
    BroadPhaseLayerInterfaceImpl BroadPhaseLayers;
    ObjectVsBroadPhaseLayerFilterImpl ObjectVsBroadPhase;
    ObjectLayerPairFilterImpl ObjectVsObject;
    JPH::PhysicsSystem System;

    // A slot table and its free slots, driven in slot order so the step is the same each time. Declared
    // after the system so they go first: a driven pose frees its anchor through the system's bodies.
    // There are few, so RemoveBody finds the ones on a body by scanning.
    std::vector<ConstraintSlot> Constraints;
    std::vector<uint32_t> FreeConstraintSlots;
    uint32_t AliveConstraints = 0;
    uint32_t VehiclesMade = 0;
    uint32_t JointsMade = 0;
    uint32_t PosesMade = 0;
    uint64_t StaleRefreshes = 0;
    JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> InBox; // kept so that looking in one allocates nothing
    bool HasStepped = false;
    PhysicsCapacityFailures CapacityFailures;
    bool TrackingStaticChanges = false;
    std::vector<Aabb3d> StaticChanges;
    // BodyDesc::TriangleSources of each body given them, by body id, until it is removed.
    std::unordered_map<uint32_t, std::vector<TriangleSource>> TriangleSources;
    // BodyDesc::SurfaceKind of each body given one, by body id, until it is removed.
    std::unordered_map<uint32_t, GameplayTagId> SurfaceKinds;
    std::unordered_set<PhysicsBodyId> Followed; // BodyDesc::IsFollowed
    std::unordered_map<PhysicsBodyId, PosedParts> PartsOfBodies;
    BodyContactListener Contacts;
    BodyPairFilters PairFilters;
    JointBreaker Breaker;
    PoseDriver Poses;
    // As they were told for the last step, but for those carried through since.
    std::vector<BodyInOpening> InOpenings;
    LinkContactFinder LinkContacts;
    LinkImages Images;
    CharacterBodies Characters;
    std::vector<CharacterBlow> CharacterBlows; // since the last step
    float LastStepSeconds = 0.0f;

    PhysicsWorldImpl()
        : Temp(kPhysicsTempAllocatorBytes)
        , Jobs(JPH::cMaxPhysicsJobs)
        , Contacts(*this)
        , PairFilters(System)
        , LinkContacts(*this)
        , Images(*this)
    {
        InBox.mHits.reserve(kInBoxAtFirst);
    }

    // Counted as refused, and not valid, when the world is full.
    [[nodiscard]] PhysicsBodyId CreateBody(const JPH::BodyCreationSettings& settings, JPH::EActivation activation);
    // Solved from the next step on, lowest priority first.
    PhysicsConstraintId HoldConstraint(JPH::Constraint& backend, uint32_t priority, HeldConstraint constraint);
    void ReleaseConstraint(uint32_t index);
    void WakePair(PhysicsBodyId a, PhysicsBodyId b);
    void Wake(std::span<const JPH::BodyID> bodies);
    // By their bounds. Valid until the next box is looked in.
    std::span<const JPH::BodyID> BodiesInBox(const JPH::AABox& box, const JPH::ObjectLayerFilter& layers);
};

// --- Backend-boundary conversions ------------------------------------------
// Engine math is float (Vec3d == Vec<3,float>), so these are plain field copies.

inline JPH::Vec3 ToJph(const Vec3d& v) { return JPH::Vec3(v.X, v.Y, v.Z); }
inline JPH::RVec3 ToJphR(const Vec3d& v) { return JPH::RVec3(v.X, v.Y, v.Z); }
inline JPH::Quat ToJph(const Quatf& q) { return JPH::Quat(q.X, q.Y, q.Z, q.W); }
inline JPH::AABox ToJph(const Aabb3d& box) { return JPH::AABox(ToJph(box.Min), ToJph(box.Max)); }

inline Vec3d FromJph(JPH::Vec3Arg v) { return Vec3d(v.GetX(), v.GetY(), v.GetZ()); }
inline Vec3d FromJphR(JPH::RVec3Arg v) { return Vec3d(float(v.GetX()), float(v.GetY()), float(v.GetZ())); }
inline Aabb3d FromJph(const JPH::AABox& box) { return Aabb3d(FromJph(box.mMin), FromJph(box.mMax)); }
inline Quatf FromJph(JPH::QuatArg q) { return Quatf(q.GetX(), q.GetY(), q.GetZ(), q.GetW()); }

inline JPH::BodyID ToJph(PhysicsBodyId id) { return JPH::BodyID(id.Value); }
inline PhysicsBodyId FromJph(JPH::BodyID id) { return PhysicsBodyId{ id.GetIndexAndSequenceNumber() }; }

inline PhysicsBodyId ChassisOf(const DrivenVehicle& vehicle) { return FromJph(vehicle.GetVehicleBody()->GetID()); }
// The vehicle whose chassis it is, or none.
[[nodiscard]] const DrivenVehicle* VehicleOn(const PhysicsWorldImpl& impl, PhysicsBodyId body);

// None for one that is not in the world.
inline JPH::Body* BodyOf(const PhysicsWorldImpl& impl, PhysicsBodyId id)
{
    return impl.System.GetBodyLockInterfaceNoLock().TryGetBody(ToJph(id));
}

// The backend's own word for no limit.
inline float Bounded(float limit) { return std::clamp(limit, -FLT_MAX, FLT_MAX); }

inline JPH::EMotionType ToJph(BodyMotion motion)
{
    switch (motion)
    {
    case BodyMotion::Static: return JPH::EMotionType::Static;
    case BodyMotion::Kinematic: return JPH::EMotionType::Kinematic;
    case BodyMotion::Dynamic: return JPH::EMotionType::Dynamic;
    }
    return JPH::EMotionType::Static;
}

inline JPH::EMotionQuality ToJph(BodyMotionQuality quality)
{
    return quality == BodyMotionQuality::Swept ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
}

inline BodyMotionQuality FromJph(JPH::EMotionQuality quality)
{
    return quality == JPH::EMotionQuality::LinearCast ? BodyMotionQuality::Swept : BodyMotionQuality::Discrete;
}

// Zero for a body the solver does not move.
inline float InverseMass(const JPH::Body& body)
{
    return body.IsDynamic() ? body.GetMotionProperties()->GetInverseMass() : 0.0f;
}

// What an impulse along `turn` adds to the body's spin; none for one the solver does not move.
inline JPH::Vec3 SpinFrom(const JPH::Body& body, JPH::Vec3Arg turn)
{
    return body.IsDynamic()
        ? body.GetMotionProperties()->MultiplyWorldSpaceInverseInertiaByVector(body.GetRotation(), turn)
        : JPH::Vec3::sZero();
}

// What gravity adds in a step of `dt`; nothing for a body it does not move.
inline JPH::Vec3 VelocityFromGravity(const JPH::PhysicsSystem& system, const JPH::Body& body, float dt)
{
    return body.IsDynamic() ? system.GetGravity() * (body.GetMotionProperties()->GetGravityFactor() * dt)
                            : JPH::Vec3::sZero();
}

// The rotation and scale part; the translation is dropped.
inline Mat3d FromJph3x3(JPH::Mat44Arg m)
{
    Mat3d out;
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column)
            out[row][column] = m(static_cast<JPH::uint>(row), static_cast<JPH::uint>(column));
    return out;
}

// Build a backend shape from a primitive descriptor. Shared by body creation and
// the query view (sweeps/overlaps build a transient shape). Returns null on a
// degenerate descriptor; callers treat that as "no shape".
inline JPH::ShapeRefC BuildShape(const CollisionShape& shape)
{
    JPH::ShapeSettings::ShapeResult result;
    switch (shape.Type)
    {
    case CollisionShapeType::Sphere:
        result = JPH::SphereShapeSettings(shape.Radius).Create();
        break;
    case CollisionShapeType::Box:
        // Zero convex radius: keeps thin authored boxes (floors, walls) valid
        // instead of failing the half-extent >= convex-radius check.
        result = JPH::BoxShapeSettings(ToJph(shape.HalfExtents), 0.0f).Create();
        break;
    case CollisionShapeType::Capsule:
        result = JPH::CapsuleShapeSettings(shape.HalfHeight, shape.Radius).Create();
        break;
    }
    if (!result.IsValid())
        return JPH::ShapeRefC();
    if (shape.IsCentered())
        return result.Get();
    const JPH::ShapeSettings::ShapeResult posed =
        JPH::RotatedTranslatedShapeSettings(ToJph(shape.Center), ToJph(shape.Orientation.Normalized()), result.Get()).Create();
    return posed.IsValid() ? posed.Get() : JPH::ShapeRefC();
}
