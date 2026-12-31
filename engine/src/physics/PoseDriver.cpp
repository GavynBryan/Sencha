#include "PoseDriver.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>

#include <math/geometry/3d/ClampedToLength.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <numbers>

namespace
{
using Axis = JPH::SixDOFConstraintSettings::EAxis;
constexpr Axis kLinearAxes[] = { Axis::TranslationX, Axis::TranslationY, Axis::TranslationZ };
constexpr Axis kAngularAxes[] = { Axis::RotationX, Axis::RotationY, Axis::RotationZ };

// What a locked response may spend on a load, past what its own follower takes to move: about
// thirty times its weight. A motor without end drives a blocked follower into what blocks it
// harder than the solver can answer, and it tips over or sinks in.
constexpr float kSpareAcceleration = 300.0f;       // metres per second squared
constexpr float kSpareAngularAcceleration = 60.0f; // radians per second squared

// A turn or a spin this small has no axis worth the name.
constexpr float kTiny = 1e-6f;

float DeltaAxisAngle(const Quatf& from, const Quatf& to, Vec3d& axisOut)
{
    Quatf delta = (to * from.Inverse()).Normalized();
    if (delta.W < 0.0f)
        delta = Quatf(-delta.X, -delta.Y, -delta.Z, -delta.W);

    const float w = delta.W > 1.0f ? 1.0f : delta.W;
    const float angle = 2.0f * JPH::ACos(w);
    const float s = std::sqrt(1.0f - w * w);
    if (s < kTiny || angle < kTiny)
    {
        axisOut = Vec3d::Zero();
        return 0.0f;
    }
    axisOut = Vec3d(delta.X / s, delta.Y / s, delta.Z / s);
    return angle;
}

// The target's frame `seconds` into the step it was given for.
BodyTransform FrameAfter(const DrivenPoseTarget& target, float seconds)
{
    BodyTransform frame = target.WorldFrame;
    frame.Position = frame.Position + target.LinearVelocity * seconds;
    const float spin = target.AngularVelocity.Magnitude();
    if (spin > kTiny)
        frame.Rotation =
            Quatf::FromAxisAngle(target.AngularVelocity * (1.0f / spin), spin * seconds) * frame.Rotation;
    return frame;
}

// Where the follower is and where its target is, as a collision step begins.
struct Pursuit
{
    Quatf Rotation;      // the follower's
    Vec3d Centre;        // the follower's centre of mass
    Vec3d CentreToFrame; // turned as the follower is
    Vec3d PositionError; // at the attachment frame
    Vec3d TurnError;     // a rotation vector
    Quatf TargetRotation;
    Vec3d TargetCentre;        // the centre of mass at the target
    Vec3d TargetCentreToFrame; // turned as the target is
};

Pursuit PursuitOf(const JPH::Body& follower, const BodyTransform& local, const BodyTransform& frame)
{
    const Quatf rotation = FromJph(follower.GetRotation());
    const Vec3d toFrame = local.Position - FromJph(follower.GetShape()->GetCenterOfMass());
    Pursuit pursuit;
    pursuit.Rotation = rotation;
    pursuit.Centre = FromJphR(follower.GetCenterOfMassPosition());
    pursuit.CentreToFrame = rotation.RotateVector(toFrame);
    pursuit.PositionError = frame.Position - (pursuit.Centre + pursuit.CentreToFrame);
    pursuit.TargetRotation = (frame.Rotation * local.Rotation.Inverse()).Normalized();
    pursuit.TargetCentreToFrame = pursuit.TargetRotation.RotateVector(toFrame);
    pursuit.TargetCentre = frame.Position - pursuit.TargetCentreToFrame;
    Vec3d axis;
    const float angle = DeltaAxisAngle(rotation, pursuit.TargetRotation, axis);
    pursuit.TurnError = axis * angle;
    return pursuit;
}

// How far off a spring may be told its target is, per unit of closing speed: told no more than that,
// a follower goes toward a target further away no faster. A spring held down by its damping settles at
// its error times its frequency over twice its damping ratio; an underdamped one peaks at about its
// error times its frequency.
float ReachPerSpeed(float hertz, float dampingRatio)
{
    return std::max(1.0f, 2.0f * dampingRatio) / (2.0f * std::numbers::pi_v<float> * hertz);
}

Vec3d SpringTargetCentre(const Pursuit& pursuit, float reach)
{
    const Vec3d off = pursuit.TargetCentre - pursuit.Centre;
    const float distance = off.Magnitude();
    return distance > reach ? pursuit.Centre + off * (reach / distance) : pursuit.TargetCentre;
}

Quatf SpringTargetRotation(const Pursuit& pursuit, float reach)
{
    const float angle = pursuit.TurnError.Magnitude();
    return angle > reach ? Quatf::FromAxisAngle(pursuit.TurnError * (1.0f / angle), reach) * pursuit.Rotation
                         : pursuit.TargetRotation;
}

void LimitForce(DrivenPose& driven, float acceleration)
{
    const float inverseMass = driven.Backend->GetBody2()->GetMotionProperties()->GetInverseMass();
    const float most = std::min(driven.MaxForce, (acceleration + kSpareAcceleration) / inverseMass);
    for (const Axis axis : kLinearAxes)
        driven.Backend->GetMotorSettings(axis).SetForceLimit(most);
}

void LimitTorque(DrivenPose& driven, float acceleration)
{
    const JPH::Vec3 inverseInertia = driven.Backend->GetBody2()->GetMotionProperties()->GetInverseInertiaDiagonal();
    for (int index = 0; index < 3; ++index)
        driven.Backend->GetMotorSettings(kAngularAxes[index])
            .SetTorqueLimit(
                std::min(driven.MaxTorque, (acceleration + kSpareAngularAcceleration) / inverseInertia[index]));
}

void SetMotor(JPH::SixDOFConstraint& joint, Axis axis, PoseDriveResponse response)
{
    joint.SetMotorState(axis, response == PoseDriveResponse::Spring ? JPH::EMotorState::Position
                                                                    : JPH::EMotorState::Velocity);
}

JPH::MotorSettings MotorOf(PoseDriveResponse response, float hertz, float damping, float mostForce, float mostTorque)
{
    const bool springs = response == PoseDriveResponse::Spring;
    return JPH::MotorSettings(springs ? hertz : 0.0f, springs ? damping : 0.0f, std::min(mostForce, FLT_MAX),
                              std::min(mostTorque, FLT_MAX));
}
} // namespace

// Joined at the follower's centre of mass and turned about its own axes of inertia, where no
// motor disturbs another. The anchor stands along the axes its target names, so a limit is along each of those.
void PoseDriver::Realize(DrivenPose& driven, const DrivenPoseConstraintDesc& desc, JPH::Body& follower,
                         const JPH::BodyInterface& bodies)
{
    JPH::BodyCreationSettings settings(new JPH::EmptyShape, follower.GetCenterOfMassPosition(), JPH::Quat::sIdentity(),
                                       JPH::EMotionType::Kinematic, PhysicsObjectLayers::Moving);
    // A target may be anywhere by the next step. What that makes the follower do is for its limits to say.
    settings.mMaxLinearVelocity = FLT_MAX;
    settings.mMaxAngularVelocity = FLT_MAX;
    driven.Anchor = { bodies.CreateBodyWithoutID(settings), AnchorFree{ &bodies } };

    const JPH::Quat inertiaAxes = follower.GetMotionProperties()->GetInertiaRotation();
    JPH::SixDOFConstraintSettings joint;
    joint.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    joint.mAxisX2 = inertiaAxes.RotateAxisX();
    joint.mAxisY2 = inertiaAxes.RotateAxisY();
    const LinearPoseDriveSettings& linear = desc.LinearDrive;
    const AngularPoseDriveSettings& angular = desc.AngularDrive;
    driven.LinearReachPerSpeed = ReachPerSpeed(linear.FrequencyHz, linear.DampingRatio);
    driven.AngularReachPerSpeed = ReachPerSpeed(angular.FrequencyHz, angular.DampingRatio);
    for (const Axis axis : kLinearAxes)
        joint.mMotorSettings[axis] =
            MotorOf(linear.Response, linear.FrequencyHz, linear.DampingRatio, linear.MaxForce, 0.0f);
    for (const Axis axis : kAngularAxes)
        joint.mMotorSettings[axis] =
            MotorOf(angular.Response, angular.FrequencyHz, angular.DampingRatio, 0.0f, angular.MaxTorque);

    driven.Backend = new JPH::SixDOFConstraint(*driven.Anchor, follower, joint);
    for (const Axis axis : kLinearAxes)
        SetMotor(*driven.Backend, axis, linear.Response);
    for (const Axis axis : kAngularAxes)
        SetMotor(*driven.Backend, axis, angular.Response);
}

void PoseDriver::BeginStep(JPH::PhysicsSystem& system, float dt)
{
    StepSeconds = dt;
    Elapsed = 0.0f;
    // Held awake: a follower at rest would not notice what it leant on being taken away.
    for (const DrivenPose* driven : Driven)
    {
        const JPH::Body& follower = *driven->Backend->GetBody2();
        system.GetBodyInterface().ActivateBody(follower.GetID());
        // Where its motion is cheapest to state, and the only time the backend lets a body be placed.
        driven->Anchor->SetPositionAndRotationInternal(follower.GetCenterOfMassPosition(),
                                                       ToJph(driven->Target.LimitAxes), false);
    }
    if (!Driven.empty())
        system.AddStepListener(this);
}

void PoseDriver::EndStep(JPH::PhysicsSystem& system, const JointBreaker& loads)
{
    if (Driven.empty())
        return;
    system.RemoveStepListener(this);
    for (DrivenPose* driven : Driven)
    {
        const JointLoad load = loads.LoadOf(*driven->Backend);
        driven->Telemetry.Force = load.Force;
        driven->Telemetry.Torque = load.Torque;
    }
    Driven.clear();
}

void PoseDriver::OnStep(const JPH::PhysicsStepListenerContext& context)
{
    for (DrivenPose* driven : Driven)
        Aim(*driven, context.mDeltaTime);
    Elapsed += context.mDeltaTime;
}

void PoseDriver::Aim(DrivenPose& driven, float seconds) const
{
    const JPH::Body& follower = *driven.Backend->GetBody2();
    const DrivenPoseTarget& target = driven.Target;
    const Pursuit pursuit = PursuitOf(follower, driven.FollowerLocalFrame, FrameAfter(target, Elapsed));
    if (Elapsed == 0.0f)
        driven.Telemetry = { .PositionError = pursuit.PositionError.Magnitude(),
                             .AngularError = pursuit.TurnError.Magnitude() };

    const float remaining = StepSeconds - Elapsed;
    const Quatf worldToAnchor = target.LimitAxes.Conjugate();
    Vec3d spin = target.AngularVelocity;
    Vec3d followerSpin = FromJph(follower.GetAngularVelocity());
    if (driven.AngularResponse == PoseDriveResponse::Locked)
    {
        spin = spin + ClampedToLength(pursuit.TurnError * (1.0f / remaining), MaxClosingAngularSpeed);
        LimitTorque(driven, (spin - followerSpin).Magnitude() / seconds);
        followerSpin = spin;
    }
    else
    {
        const Quatf rotation = SpringTargetRotation(pursuit, MaxClosingAngularSpeed * driven.AngularReachPerSpeed);
        driven.Backend->SetTargetOrientationBS(ToJph(worldToAnchor * rotation));
    }

    Vec3d velocity = target.LinearVelocity;
    const Vec3d anchorAt = FromJphR(driven.Anchor->GetCenterOfMassPosition());
    if (driven.LinearResponse == PoseDriveResponse::Locked)
    {
        velocity = velocity + ClampedToLength(pursuit.PositionError * (1.0f / remaining), MaxClosingSpeed)
            - followerSpin.Cross(pursuit.CentreToFrame);
        LimitForce(driven, (velocity - FromJph(follower.GetLinearVelocity())).Magnitude() / seconds);
    }
    else
    {
        velocity = velocity - target.AngularVelocity.Cross(pursuit.TargetCentreToFrame);
        const Vec3d centre = SpringTargetCentre(pursuit, MaxClosingSpeed * driven.LinearReachPerSpeed);
        driven.Backend->SetTargetPositionCS(ToJph(worldToAnchor.RotateVector(centre - anchorAt)));
    }
    // The motors measure the anchor's velocity where the follower is.
    driven.Anchor->SetLinearVelocity(ToJph(velocity - spin.Cross(pursuit.Centre - anchorAt)));
    driven.Anchor->SetAngularVelocity(ToJph(spin));
}
