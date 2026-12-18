// PhysicsWorld's joints: what each description becomes in the backend, and the one way
// every kind is checked, made and held.

#include <physics/PhysicsWorld.h>

#include "PhysicsWorldImpl.h"
#include "PulleyJoint.h"

#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>

namespace
{
constexpr JPH::EConstraintSpace kBodySpace = JPH::EConstraintSpace::LocalToBodyCOM;
// How hard a motor closes on a position: a load under gravity rests a centimetre off it.
constexpr float kPositionMotorHz = 5.0f;
constexpr float kPositionMotorDampingRatio = 1.0f;

// The backend's own word for no limit.
float Bounded(float limit)
{
    return std::clamp(limit, -FLT_MAX, FLT_MAX);
}

// No component is infinite, NaN or too large to square.
bool IsUsable(const Vec3d& point)
{
    return std::isfinite(point.SqrMagnitude());
}

bool IsUsable(const JointFrame& frame)
{
    constexpr float smallestSqr = 1e-12f;
    const Vec3d side = frame.Axis.Cross(frame.Normal);
    return IsUsable(frame.Anchor) && IsUsable(frame.Axis) && IsUsable(frame.Normal) && IsUsable(side)
        && frame.Axis.SqrMagnitude() > smallestSqr && frame.Normal.SqrMagnitude() > smallestSqr
        && side.SqrMagnitude() > 1e-6f * frame.Axis.SqrMagnitude() * frame.Normal.SqrMagnitude();
}

bool IsUsable(const JointMotor& motor)
{
    return std::isfinite(motor.Target) && motor.MaxForce >= 0.0f;
}

bool IsUsable(const JointBreakLimits& limits)
{
    return limits.Force >= 0.0f && limits.Torque >= 0.0f;
}

bool HoldsZero(float min, float max)
{
    return min <= 0.0f && max >= 0.0f;
}

bool IsUsable(const FixedConstraintDesc& desc)
{
    const float turn = desc.BInA.Rotation.LengthSquared();
    return IsUsable(desc.BInA.Position) && std::isfinite(turn) && turn > 0.0f;
}

bool IsUsable(const BallConstraintDesc& desc)
{
    return IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB);
}

bool IsUsable(const HingeConstraintDesc& desc)
{
    return IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB) && IsUsable(desc.Motor)
        && HoldsZero(desc.MinAngle, desc.MaxAngle) && desc.MinAngle < desc.MaxAngle
        && desc.MinAngle >= -JPH::JPH_PI && desc.MaxAngle <= JPH::JPH_PI;
}

bool IsUsable(const DistanceConstraintDesc& desc)
{
    return IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB) && std::isfinite(desc.MinDistance)
        && desc.MinDistance >= 0.0f && desc.MinDistance <= desc.MaxDistance;
}

bool IsUsable(const SliderConstraintDesc& desc)
{
    return IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB) && IsUsable(desc.Motor)
        && HoldsZero(desc.MinPosition, desc.MaxPosition) && desc.MinPosition < desc.MaxPosition;
}

bool IsUsable(const SwingTwistConstraintDesc& desc)
{
    return IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB) && desc.MaxSwing >= 0.0f
        && desc.MaxSwing <= JPH::JPH_PI && HoldsZero(desc.MinTwist, desc.MaxTwist)
        && desc.MinTwist >= -JPH::JPH_PI && desc.MaxTwist <= JPH::JPH_PI;
}

bool IsUsable(const PulleyConstraintDesc& desc)
{
    return IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB) && IsUsable(desc.WorldPointA)
        && IsUsable(desc.WorldPointB) && std::isfinite(desc.Ratio) && desc.Ratio > 0.0f
        && std::isfinite(desc.Length) && desc.Length > 0.0f;
}

// From the centre of mass, where the backend measures from.
JPH::RVec3 FromCentre(const JPH::Body& body, const Vec3d& point)
{
    return JPH::RVec3(ToJph(point) - body.GetShape()->GetCenterOfMass());
}

// The frame's directions as the backend needs them: of unit length and square.
struct JointAxes
{
    JPH::Vec3 Axis;
    JPH::Vec3 Normal;
};

JointAxes AxesOf(const JointFrame& frame)
{
    const Vec3d axis = frame.Axis.Normalized();
    const Vec3d normal = frame.Normal.Normalized();
    return { ToJph(axis), ToJph((normal - axis * axis.Dot(normal)).Normalized()) };
}

JPH::MotorSettings SettingsOf(const JointMotor& motor)
{
    const float most = Bounded(motor.MaxForce);
    return JPH::MotorSettings(kPositionMotorHz, kPositionMotorDampingRatio, most, most);
}

JPH::EMotorState StateOf(const JointMotor& motor)
{
    switch (motor.Mode)
    {
    case JointMotorMode::Off: return JPH::EMotorState::Off;
    case JointMotorMode::Velocity: return JPH::EMotorState::Velocity;
    case JointMotorMode::Position: return JPH::EMotorState::Position;
    }
    return JPH::EMotorState::Off;
}

void Drive(JPH::HingeConstraint& hinge, const JointMotor& motor)
{
    hinge.GetMotorSettings() = SettingsOf(motor);
    hinge.SetTargetAngularVelocity(motor.Target);
    hinge.SetTargetAngle(motor.Target);
    hinge.SetMotorState(StateOf(motor));
}

void Drive(JPH::SliderConstraint& slider, const JointMotor& motor)
{
    slider.GetMotorSettings() = SettingsOf(motor);
    slider.SetTargetVelocity(motor.Target);
    slider.SetTargetPosition(motor.Target);
    slider.SetMotorState(StateOf(motor));
}

float PositionOf(const JPH::HingeConstraint& hinge)
{
    return hinge.GetCurrentAngle();
}

float PositionOf(const JPH::SliderConstraint& slider)
{
    return slider.GetCurrentPosition();
}

// `use` is given the joint as what it is, one of the two kinds with a motor.
template <typename Use>
auto WithMotorJoint(JPH::TwoBodyConstraint& joint, Use use)
{
    if (joint.GetSubType() == JPH::EConstraintSubType::Hinge)
        return use(static_cast<JPH::HingeConstraint&>(joint));
    assert(joint.GetSubType() == JPH::EConstraintSubType::Slider);
    return use(static_cast<JPH::SliderConstraint&>(joint));
}

// Anchored where the two centres of mass balance, or on the one that moves, which is
// where the solver corrects an error with the least turning.
JPH::TwoBodyConstraint* MakeJoint(const FixedConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    const JPH::Quat turn = ToJph(desc.BInA.Rotation.Normalized());
    const JPH::Vec3 centreA = a.GetShape()->GetCenterOfMass();
    const JPH::Vec3 centreB = b.GetShape()->GetCenterOfMass();
    const JPH::Vec3 offset = ToJph(desc.BInA.Position);
    const float shareA = InverseMass(a) / (InverseMass(a) + InverseMass(b));
    const JPH::Vec3 anchorInA = shareA * centreA + (1.0f - shareA) * (offset + turn * centreB);

    JPH::FixedConstraintSettings settings;
    settings.mSpace = kBodySpace;
    settings.mPoint1 = JPH::RVec3(anchorInA - centreA);
    settings.mAxisX1 = turn.RotateAxisX();
    settings.mAxisY1 = turn.RotateAxisY();
    settings.mPoint2 = JPH::RVec3(turn.InverseRotate(anchorInA - offset) - centreB);
    return settings.Create(a, b);
}

JPH::TwoBodyConstraint* MakeJoint(const BallConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    JPH::PointConstraintSettings settings;
    settings.mSpace = kBodySpace;
    settings.mPoint1 = FromCentre(a, desc.AnchorInA);
    settings.mPoint2 = FromCentre(b, desc.AnchorInB);
    return settings.Create(a, b);
}

JPH::TwoBodyConstraint* MakeJoint(const HingeConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    const JointAxes axesA = AxesOf(desc.FrameInA);
    const JointAxes axesB = AxesOf(desc.FrameInB);
    JPH::HingeConstraintSettings settings;
    settings.mSpace = kBodySpace;
    settings.mPoint1 = FromCentre(a, desc.FrameInA.Anchor);
    settings.mHingeAxis1 = axesA.Axis;
    settings.mNormalAxis1 = axesA.Normal;
    settings.mPoint2 = FromCentre(b, desc.FrameInB.Anchor);
    settings.mHingeAxis2 = axesB.Axis;
    settings.mNormalAxis2 = axesB.Normal;
    settings.mLimitsMin = desc.MinAngle;
    settings.mLimitsMax = desc.MaxAngle;
    auto* const hinge = new JPH::HingeConstraint(a, b, settings);
    Drive(*hinge, desc.Motor);
    return hinge;
}

JPH::TwoBodyConstraint* MakeJoint(const DistanceConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    JPH::DistanceConstraintSettings settings;
    settings.mSpace = kBodySpace;
    settings.mPoint1 = FromCentre(a, desc.AnchorInA);
    settings.mPoint2 = FromCentre(b, desc.AnchorInB);
    settings.mMinDistance = desc.MinDistance;
    settings.mMaxDistance = Bounded(desc.MaxDistance);
    return settings.Create(a, b);
}

JPH::TwoBodyConstraint* MakeJoint(const SliderConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    const JointAxes axesA = AxesOf(desc.FrameInA);
    const JointAxes axesB = AxesOf(desc.FrameInB);
    JPH::SliderConstraintSettings settings;
    settings.mSpace = kBodySpace;
    settings.mPoint1 = FromCentre(a, desc.FrameInA.Anchor);
    settings.mSliderAxis1 = axesA.Axis;
    settings.mNormalAxis1 = axesA.Normal;
    settings.mPoint2 = FromCentre(b, desc.FrameInB.Anchor);
    settings.mSliderAxis2 = axesB.Axis;
    settings.mNormalAxis2 = axesB.Normal;
    settings.mLimitsMin = Bounded(desc.MinPosition);
    settings.mLimitsMax = Bounded(desc.MaxPosition);
    auto* const slider = new JPH::SliderConstraint(a, b, settings);
    Drive(*slider, desc.Motor);
    return slider;
}

JPH::TwoBodyConstraint* MakeJoint(const SwingTwistConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    const JointAxes axesA = AxesOf(desc.FrameInA);
    const JointAxes axesB = AxesOf(desc.FrameInB);
    JPH::SwingTwistConstraintSettings settings;
    settings.mSpace = kBodySpace;
    settings.mPosition1 = FromCentre(a, desc.FrameInA.Anchor);
    settings.mTwistAxis1 = axesA.Axis;
    settings.mPlaneAxis1 = axesA.Normal;
    settings.mPosition2 = FromCentre(b, desc.FrameInB.Anchor);
    settings.mTwistAxis2 = axesB.Axis;
    settings.mPlaneAxis2 = axesB.Normal;
    settings.mNormalHalfConeAngle = desc.MaxSwing;
    settings.mPlaneHalfConeAngle = desc.MaxSwing;
    settings.mTwistMinAngle = desc.MinTwist;
    settings.mTwistMaxAngle = desc.MaxTwist;
    return settings.Create(a, b);
}

JPH::TwoBodyConstraint* MakeJoint(const PulleyConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    JPH::PulleyConstraintSettings settings;
    settings.mSpace = kBodySpace;
    settings.mBodyPoint1 = FromCentre(a, desc.AnchorInA);
    settings.mFixedPoint1 = ToJphR(desc.WorldPointA);
    settings.mBodyPoint2 = FromCentre(b, desc.AnchorInB);
    settings.mFixedPoint2 = ToJphR(desc.WorldPointB);
    settings.mRatio = desc.Ratio;
    settings.mMaxLength = desc.Length;
    return new PulleyJoint(a, b, settings);
}

template <typename Desc>
PhysicsConstraintId AddJoint(PhysicsWorldImpl& impl, const Desc& desc)
{
    JPH::Ref<JPH::TwoBodyConstraint> joint;
    if (IsUsable(desc) && IsUsable(desc.Break))
    {
        const JPH::BodyID ids[] = { ToJph(desc.A.Body), ToJph(desc.B.Body) };
        const JPH::BodyLockMultiWrite lock(impl.System.GetBodyLockInterface(), ids, 2);
        JPH::Body* const a = desc.A.IsWorld ? &JPH::Body::sFixedToWorld : lock.GetBody(0);
        JPH::Body* const b = desc.B.IsWorld ? &JPH::Body::sFixedToWorld : lock.GetBody(1);
        if (a != nullptr && b != nullptr && a != b && (a->IsDynamic() || b->IsDynamic()))
            joint = MakeJoint(desc, *a, *b);
    }
    if (joint == nullptr)
    {
        assert(false && "A joint needs two different ends, each the world or a live body and at least one of them "
                        "dynamic, and a usable description (docs/physics/rigid-bodies.md, \"Joints\")");
        return PhysicsConstraintId{};
    }
    // Solved in the order made: the backend's own order changes when a joint is removed.
    joint->SetConstraintPriority(impl.JointsMade++);
    impl.System.AddConstraint(joint);
    impl.WakePair(desc.A.Body, desc.B.Body);

    Joint held{ .A = desc.A.Body, .B = desc.B.Body, .Backend = joint, .Motor = {} };
    if constexpr (requires { desc.Motor; })
        held.Motor = desc.Motor;
    const PhysicsConstraintId id = impl.HoldConstraint(std::move(held));
    impl.Breaker.Watch(id, *joint, desc.Break, desc.UserData);
    return id;
}
} // namespace

PhysicsConstraintId PhysicsWorld::AddFixedConstraint(const FixedConstraintDesc& desc)
{
    return AddJoint(*Impl, desc);
}

PhysicsConstraintId PhysicsWorld::AddBallConstraint(const BallConstraintDesc& desc)
{
    return AddJoint(*Impl, desc);
}

PhysicsConstraintId PhysicsWorld::AddHingeConstraint(const HingeConstraintDesc& desc)
{
    return AddJoint(*Impl, desc);
}

PhysicsConstraintId PhysicsWorld::AddDistanceConstraint(const DistanceConstraintDesc& desc)
{
    return AddJoint(*Impl, desc);
}

PhysicsConstraintId PhysicsWorld::AddSliderConstraint(const SliderConstraintDesc& desc)
{
    return AddJoint(*Impl, desc);
}

PhysicsConstraintId PhysicsWorld::AddSwingTwistConstraint(const SwingTwistConstraintDesc& desc)
{
    return AddJoint(*Impl, desc);
}

PhysicsConstraintId PhysicsWorld::AddPulleyConstraint(const PulleyConstraintDesc& desc)
{
    return AddJoint(*Impl, desc);
}

void PhysicsWorld::SetJointMotor(PhysicsConstraintId id, const JointMotor& motor)
{
    if (!IsConstraintValid(id))
        return;
    Joint* const joint = std::get_if<Joint>(&Impl->Constraints[id.Index].Held);
    if (joint == nullptr || !joint->Motor.has_value() || *joint->Motor == motor)
        return;
    if (!IsUsable(motor))
    {
        assert(false && "SetJointMotor: needs a finite target and a maximum of zero or more");
        return;
    }
    joint->Motor = motor;
    WithMotorJoint(*joint->Backend, [&motor](auto& backend) { Drive(backend, motor); });
    Impl->WakePair(joint->A, joint->B);
}

float PhysicsWorld::GetJointPosition(PhysicsConstraintId id) const
{
    if (!IsConstraintValid(id))
        return 0.0f;
    const Joint* const joint = std::get_if<Joint>(&Impl->Constraints[id.Index].Held);
    if (joint == nullptr || !joint->Motor.has_value())
        return 0.0f;
    return WithMotorJoint(*joint->Backend, [](const auto& backend) { return PositionOf(backend); });
}

std::span<const BrokenConstraint> PhysicsWorld::BrokenConstraints() const
{
    return Impl->Breaker.Broken();
}
