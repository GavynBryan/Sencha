// PhysicsWorld's joints: what each description becomes in the backend, and the one way
// every kind is checked, made and held.

#include <physics/PhysicsWorld.h>

#include <math/StoppingSpeed.h>
#include <physics/JointFaults.h>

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
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace
{
constexpr JPH::EConstraintSpace kBodySpace = JPH::EConstraintSpace::LocalToBodyCOM;
// How hard a motor closes on a position: a load under gravity rests a centimetre off it.
constexpr float kPositionMotorHz = 5.0f;
constexpr float kPositionMotorDampingRatio = 1.0f;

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

void SetTargetSpeed(JPH::HingeConstraint& hinge, float speed)
{
    hinge.SetTargetAngularVelocity(speed);
}

void SetTargetSpeed(JPH::SliderConstraint& slider, float speed)
{
    slider.SetTargetVelocity(speed);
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
    // The backend's plane angle is the lean toward its plane axis, and its normal angle the one out of that plane.
    settings.mPlaneHalfConeAngle = desc.MaxSwing;
    settings.mNormalHalfConeAngle = desc.MaxSwingAcross;
    settings.mTwistMinAngle = desc.MinTwist;
    settings.mTwistMaxAngle = desc.MaxTwist;
    settings.mMaxFrictionTorque = desc.Friction;
    return settings.Create(a, b);
}

// The backend's own ball has no friction, so one that has it is a swing and twist joint with every turn free.
JPH::TwoBodyConstraint* MakeJoint(const BallConstraintDesc& desc, JPH::Body& a, JPH::Body& b)
{
    constexpr float kFree = std::numbers::pi_v<float>;
    if (desc.Friction > 0.0f)
        return MakeJoint(SwingTwistConstraintDesc{ .FrameInA = { .Anchor = desc.AnchorInA },
                                                   .FrameInB = { .Anchor = desc.AnchorInB },
                                                   .MaxSwing = kFree,
                                                   .MaxSwingAcross = kFree,
                                                   .MinTwist = -kFree,
                                                   .MaxTwist = kFree,
                                                   .Friction = desc.Friction },
                         a, b);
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
    settings.mMaxFrictionTorque = desc.Friction;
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
    settings.mMaxFrictionForce = desc.Friction;
    auto* const slider = new JPH::SliderConstraint(a, b, settings);
    Drive(*slider, desc.Motor);
    return slider;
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

// The bodies at a joint's two ends, locked while this lives. Null for a body that is gone.
struct LockedEnds
{
    LockedEnds(const PhysicsWorldImpl& impl, const JointEnd& a, const JointEnd& b)
        : Ids{ ToJph(a.Body), ToJph(b.Body) }
        , Lock(impl.System.GetBodyLockInterface(), Ids, 2)
        , A(a.IsWorld ? &JPH::Body::sFixedToWorld : Lock.GetBody(0))
        , B(b.IsWorld ? &JPH::Body::sFixedToWorld : Lock.GetBody(1))
    {
    }

    [[nodiscard]] bool MayBeJoined() const
    {
        return A != nullptr && B != nullptr && A != B && (A->IsDynamic() || B->IsDynamic());
    }

    JPH::BodyID Ids[2];
    JPH::BodyLockMultiWrite Lock;
    JPH::Body* A;
    JPH::Body* B;
};

template <typename Desc>
PhysicsConstraintId AddJoint(PhysicsWorldImpl& impl, const Desc& desc)
{
    JPH::Ref<JPH::TwoBodyConstraint> joint;
    if (FaultOf(desc) == JointFault::None)
    {
        const LockedEnds ends(impl, desc.A, desc.B);
        if (ends.MayBeJoined())
            joint = MakeJoint(desc, *ends.A, *ends.B);
    }
    if (joint == nullptr)
    {
        assert(false && "A joint needs two different ends, each the world or a live body and at least one of them "
                        "dynamic, and a usable description (docs/physics/rigid-bodies.md, \"Joints\")");
        return PhysicsConstraintId{};
    }
    impl.WakePair(desc.A.Body, desc.B.Body);

    Joint held{ .A = desc.A.Body, .B = desc.B.Body, .Backend = joint, .Motor = {} };
    if constexpr (requires { desc.Motor; })
        held.Motor = desc.Motor;
    const PhysicsConstraintId id = impl.HoldConstraint(*joint, kFirstJointPriority + impl.JointsMade++, std::move(held));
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

bool PhysicsWorld::CanJoin(const JointEnd& a, const JointEnd& b) const
{
    return LockedEnds(*Impl, a, b).MayBeJoined();
}

namespace
{
JPH::Constraint* BackendOf(const std::monostate&) { return nullptr; }
JPH::Constraint* BackendOf(const JPH::Ref<DrivenVehicle>& vehicle) { return vehicle; }
template <typename Constraint>
JPH::Constraint* BackendOf(const Constraint& constraint) { return constraint.Backend; }
} // namespace

void PhysicsWorld::OrderConstraints(std::span<const PhysicsConstraintId> constraints)
{
    // Each kind holds places in a range of its own, so it is ordered among itself.
    std::array<std::vector<JPH::Constraint*>, std::variant_size_v<HeldConstraint>> kinds;
    std::vector<bool> taken(Impl->Constraints.size(), false);
    for (const PhysicsConstraintId id : constraints)
    {
        if (!IsConstraintValid(id) || taken[id.Index])
            continue;
        taken[id.Index] = true;
        const HeldConstraint& held = Impl->Constraints[id.Index].Held;
        kinds[held.index()].push_back(std::visit([](const auto& kind) { return BackendOf(kind); }, held));
    }
    for (const std::vector<JPH::Constraint*>& kind : kinds)
    {
        std::vector<uint32_t> places;
        places.reserve(kind.size());
        for (const JPH::Constraint* constraint : kind)
            places.push_back(constraint->GetConstraintPriority());
        std::ranges::sort(places);
        for (std::size_t index = 0; index < kind.size(); ++index)
            kind[index]->SetConstraintPriority(places[index]);
    }
}

// A motor of any strength that pushes on past a limit is met by the limit with as much, and both carry what
// they built up into the next step. Turned round, it would first have to work all of that off.
void StepMotorSpeed(Joint& joint, float dt)
{
    if (!joint.Motor || joint.Motor->Mode != JointMotorMode::Velocity)
    {
        joint.MotorSpeed = 0.0f;
        return;
    }
    WithMotorJoint(*joint.Backend, [&](auto& backend) {
        constexpr float kEndless = std::numeric_limits<float>::infinity();
        const float position = PositionOf(backend);
        const float behind = backend.HasLimits() ? position - backend.GetLimitsMin() : kEndless;
        const float ahead = backend.HasLimits() ? backend.GetLimitsMax() - position : kEndless;
        joint.MotorSpeed =
            SpeedWithinRoom(joint.MotorSpeed, joint.Motor->Target, behind, ahead, joint.Motor->Acceleration, dt);
        SetTargetSpeed(backend, joint.MotorSpeed);
    });
}

void PhysicsWorld::SetJointMotor(PhysicsConstraintId id, const JointMotor& motor)
{
    if (!IsConstraintValid(id))
        return;
    Joint* const joint = std::get_if<Joint>(&Impl->Constraints[id.Index].Held);
    if (joint == nullptr || !joint->Motor.has_value() || *joint->Motor == motor)
        return;
    if (FaultOf(motor) != JointFault::None)
    {
        assert(false && "SetJointMotor: needs a finite target, a maximum of zero or more and an acceleration");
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
