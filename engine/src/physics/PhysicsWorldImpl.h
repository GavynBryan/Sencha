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
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <optional>
#include <unordered_map>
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
#include "JointBreaker.h"
#include "PhysicsLayers.h"

// 16 MB of scratch for one Update. Ample for room-scale zones; the allocator
// asserts rather than grows, which would surface here as a clear failure.
inline constexpr unsigned int kPhysicsTempAllocatorBytes = 16u * 1024u * 1024u;

// One driven pose constraint's backend-side record. The realization drives
// the follower's velocities toward the desired frame before each step; the
// solver then resolves contacts normally, which is what keeps collision
// response intact and the relationship one-way. The realization is private to
// the impl and swappable (a solver-side constraint against a hidden anchor is
// the recorded alternative if compliance tuning demands it).
struct DrivenPose
{
    PhysicsBodyId Follower;
    BodyTransform FollowerLocalFrame;
    LinearPoseDriveSettings LinearDrive;
    AngularPoseDriveSettings AngularDrive;
    uint64_t UserData = 0;

    DrivenPoseTarget Target{};
    bool Refreshed = false; // set by SetDrivenPoseTarget, cleared by Step

    PhysicsConstraintTelemetry Telemetry{};
};

// Either end may be no body, which is the world.
struct Joint
{
    PhysicsBodyId A;
    PhysicsBodyId B;
    JPH::Ref<JPH::TwoBodyConstraint> Backend;
    std::optional<JointMotor> Motor; // on the joints that have one
};

struct ConstraintSlot
{
    uint32_t Generation = 1; // bumped at release; stale handles never resolve
    std::variant<std::monostate, DrivenPose, Joint> Held; // nothing while the slot is free
};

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

    // Slot table + free list; iteration in slot order keeps driving
    // deterministic. Constraint counts are small (grabs, carries, machinery),
    // so RemoveBody's dependent-constraint sweep is a plain scan.
    std::vector<ConstraintSlot> Constraints;
    std::vector<uint32_t> FreeConstraintSlots;
    uint32_t AliveConstraints = 0;
    uint32_t JointsMade = 0;
    uint64_t StaleRefreshes = 0;
    PhysicsCapacityFailures CapacityFailures;
    bool TrackingStaticChanges = false;
    std::vector<Aabb3d> StaticChanges;
    // BodyDesc::TriangleSources of each body given them, by body id, until it is removed.
    std::unordered_map<uint32_t, std::vector<TriangleSource>> TriangleSources;
    BodyContactListener Contacts;
    BodyPairFilters PairFilters;
    JointBreaker Breaker;

    // From PhysicsWorldConfig (see its comment on tunneling).
    float MaxDriveClosingSpeed = 50.0f;
    float MaxDriveClosingAngularSpeed = 30.0f;

    PhysicsWorldImpl()
        : Temp(kPhysicsTempAllocatorBytes)
        , Jobs(JPH::cMaxPhysicsJobs)
        , Contacts(*this)
        , PairFilters(System)
    {
    }

    PhysicsConstraintId HoldConstraint(std::variant<std::monostate, DrivenPose, Joint> constraint);
    void ReleaseConstraint(uint32_t index);
    void WakePair(PhysicsBodyId a, PhysicsBodyId b);
};

// --- Backend-boundary conversions ------------------------------------------
// Engine math is float (Vec3d == Vec<3,float>), so these are plain field copies.

inline JPH::Vec3 ToJph(const Vec3d& v) { return JPH::Vec3(v.X, v.Y, v.Z); }
inline JPH::RVec3 ToJphR(const Vec3d& v) { return JPH::RVec3(v.X, v.Y, v.Z); }
inline JPH::Quat ToJph(const Quatf& q) { return JPH::Quat(q.X, q.Y, q.Z, q.W); }

inline Vec3d FromJph(JPH::Vec3Arg v) { return Vec3d(v.GetX(), v.GetY(), v.GetZ()); }
inline Vec3d FromJphR(JPH::RVec3Arg v) { return Vec3d(float(v.GetX()), float(v.GetY()), float(v.GetZ())); }
inline Quatf FromJph(JPH::QuatArg q) { return Quatf(q.GetX(), q.GetY(), q.GetZ(), q.GetW()); }

inline JPH::BodyID ToJph(PhysicsBodyId id) { return JPH::BodyID(id.Value); }
inline PhysicsBodyId FromJph(JPH::BodyID id) { return PhysicsBodyId{ id.GetIndexAndSequenceNumber() }; }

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
