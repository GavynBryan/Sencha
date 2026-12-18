#pragma once

#include <cstdint>
#include <limits>
#include <numbers>

#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

struct PhysicsConstraintId
{
    static constexpr uint32_t kInvalid = 0xffffffffu;

    uint32_t Index = kInvalid;
    uint32_t Generation = 0;

    [[nodiscard]] bool IsValid() const { return Index != kInvalid; }
    friend bool operator==(PhysicsConstraintId, PhysicsConstraintId) = default;
};

//=============================================================================
// Driven pose constraint vocabulary
//
// Backend-free, like PhysicsTypes.h. The backend's whole contract is: drive
// this follower-local frame toward this world-space frame, one-way, while the
// follower collides normally. It never sees the target entity or its local
// attachment frame; frame and velocity composition belong to the ECS-side
// binding. The hidden realization never leaks through these types.
//=============================================================================

enum class PoseDriveResponse : uint8_t
{
    Locked,
    Spring,
};

struct LinearPoseDriveSettings
{
    PoseDriveResponse Response = PoseDriveResponse::Locked;
    float FrequencyHz = 0.0f;
    float DampingRatio = 1.0f;
    float MaxForce = std::numeric_limits<float>::infinity();
};

struct AngularPoseDriveSettings
{
    PoseDriveResponse Response = PoseDriveResponse::Locked;
    float FrequencyHz = 0.0f;
    float DampingRatio = 1.0f;
    float MaxTorque = std::numeric_limits<float>::infinity();
};

struct DrivenPoseConstraintDesc
{
    PhysicsBodyId Follower;

    // Attachment frame on the follower, in body space. The backend drives this
    // frame toward the target's world frame.
    BodyTransform FollowerLocalFrame{ Vec3d::Zero(), Quatf::Identity() };

    LinearPoseDriveSettings LinearDrive;
    AngularPoseDriveSettings AngularDrive;

    uint64_t UserData = 0;
};

// Per-step target input. WorldFrame is the target frame at the beginning of the
// upcoming physics step. LinearVelocity and AngularVelocity describe how that
// frame moves through the step, so locked response corrects the current error
// and adds feed-forward motion exactly once.
//
// Velocities are evaluated at the frame origin (v + w x r for off-center
// frames), not at the target object's origin; that composition is the caller's
// job.
struct DrivenPoseTarget
{
    BodyTransform WorldFrame{ Vec3d::Zero(), Quatf::Identity() };
    Vec3d LinearVelocity = Vec3d::Zero();
    Vec3d AngularVelocity = Vec3d::Zero();

    // A discontinuity: the follower snaps to the frame instead of chasing it,
    // so a teleport never manufactures an enormous synthetic velocity.
    bool Teleported = false;
};

// Read after a step, until the constraint is removed. The velocity-drive
// prototype cannot report physical force or torque because it does not expose a
// solver impulse. These diagnostics therefore name exactly what was commanded;
// P3 replaces them with force/torque only when a real solver-side realization
// can aggregate impulses over the outer fixed step.
struct PhysicsConstraintTelemetry
{
    float PositionError = 0.0f;
    float AngularError = 0.0f;
    float CommandedLinearSpeed = 0.0f;
    float CommandedAngularSpeed = 0.0f;
};

//=============================================================================
// Joints (docs/physics/rigid-bodies.md, "Joints")
//
// Each joins two bodies, `A` and `B`, at least one of them dynamic. An end left as
// no body is the world: what is given in that end's space is then in world space. A
// body that has been removed is not the world, and a joint to it is refused.
// Positions and directions are in the space GetBodyTransform gives, not the centre
// of mass's. Angles are in radians.
//=============================================================================

// A joint that carries more than either in a step is removed after it and is in
// PhysicsWorld::BrokenConstraints. A ball, a distance joint and a pulley carry no torque.
struct JointBreakLimits
{
    float Force = std::numeric_limits<float>::infinity();  // newtons
    float Torque = std::numeric_limits<float>::infinity(); // newton metres
};

// What one end of a joint is tied to. The world has to be asked for: an end with no body is
// refused, as no body is also what a failed AddBody returns.
struct JointEnd
{
    PhysicsBodyId Body{};
    bool IsWorld = false;

    constexpr JointEnd() = default;
    constexpr JointEnd(PhysicsBodyId body) : Body(body) {}
    [[nodiscard]] static constexpr JointEnd World()
    {
        JointEnd end;
        end.IsWorld = true;
        return end;
    }
};

// Where a joint holds one of its ends, with a direction to it. The joint reads zero where both ends'
// axes and normals agree. Neither need be of unit length, nor the normal square to the
// axis, but it may not lie along it.
struct JointFrame
{
    Vec3d Anchor = Vec3d::Zero();
    Vec3d Axis = Vec3d::Up();
    Vec3d Normal = Vec3d::Right();
};

enum class JointMotorMode : uint8_t
{
    Off,
    Velocity,
    Position,
};

// `Target` is radians or radians a second on a hinge, metres or metres a second on a
// slider. Position is held to the joint's limits.
struct JointMotor
{
    JointMotorMode Mode = JointMotorMode::Off;
    float Target = 0.0f;
    float MaxForce = std::numeric_limits<float>::infinity(); // newtons, or newton metres on a hinge

    friend bool operator==(const JointMotor&, const JointMotor&) = default;
};

// Holds `B` at the pose `BInA`.
struct FixedConstraintDesc
{
    JointEnd A{};
    JointEnd B{};
    BodyTransform BInA{ Vec3d::Zero(), Quatf::Identity() };
    JointBreakLimits Break{};
    uint64_t UserData = 0;
};

// Holds the anchors together and leaves every turn free.
struct BallConstraintDesc
{
    JointEnd A{};
    JointEnd B{};
    Vec3d AnchorInA = Vec3d::Zero();
    Vec3d AnchorInB = Vec3d::Zero();
    JointBreakLimits Break{};
    uint64_t UserData = 0;
};

// Holds the anchors together and leaves `B` to turn about the axis, right-handed from
// `A`. The limits are within half a turn either way, with zero between them.
struct HingeConstraintDesc
{
    JointEnd A{};
    JointEnd B{};
    JointFrame FrameInA{};
    JointFrame FrameInB{};
    float MinAngle = -std::numbers::pi_v<float>;
    float MaxAngle = std::numbers::pi_v<float>;
    JointMotor Motor{};
    JointBreakLimits Break{};
    uint64_t UserData = 0;
};

// Holds the anchors between the two distances of each other.
struct DistanceConstraintDesc
{
    JointEnd A{};
    JointEnd B{};
    Vec3d AnchorInA = Vec3d::Zero();
    Vec3d AnchorInB = Vec3d::Zero();
    float MinDistance = 0.0f;
    float MaxDistance = std::numeric_limits<float>::infinity();
    JointBreakLimits Break{};
    uint64_t UserData = 0;
};

// Leaves `B` to move along `A`'s axis and holds every turn. Zero is where the anchors
// meet, and lies between the limits.
struct SliderConstraintDesc
{
    JointEnd A{};
    JointEnd B{};
    JointFrame FrameInA{};
    JointFrame FrameInB{};
    float MinPosition = -std::numeric_limits<float>::infinity();
    float MaxPosition = std::numeric_limits<float>::infinity();
    JointMotor Motor{};
    JointBreakLimits Break{};
    uint64_t UserData = 0;
};

// Holds the anchors together; `B`'s axis leans at most `MaxSwing` from `A`'s, and turns
// about itself between the twists, with zero between them. Zero for all holds every turn.
struct SwingTwistConstraintDesc
{
    JointEnd A{};
    JointEnd B{};
    JointFrame FrameInA{};
    JointFrame FrameInB{};
    float MaxSwing = 0.0f;
    float MinTwist = 0.0f;
    float MaxTwist = 0.0f;
    JointBreakLimits Break{};
    uint64_t UserData = 0;
};

// A rope from `A` over two points fixed in the world to `B`. The distance from `A` to
// its point and `Ratio` times the distance from `B` to its own come to at most `Length`.
struct PulleyConstraintDesc
{
    JointEnd A{};
    JointEnd B{};
    Vec3d AnchorInA = Vec3d::Zero();
    Vec3d AnchorInB = Vec3d::Zero();
    Vec3d WorldPointA = Vec3d::Zero();
    Vec3d WorldPointB = Vec3d::Zero();
    float Ratio = 1.0f;
    float Length = 0.0f; // must be given: zero is refused
    JointBreakLimits Break{};
    uint64_t UserData = 0;
};

// The id is no longer valid and is never given again; it names the joint that broke.
struct BrokenConstraint
{
    PhysicsConstraintId Constraint{};
    uint64_t UserData = 0;
};
