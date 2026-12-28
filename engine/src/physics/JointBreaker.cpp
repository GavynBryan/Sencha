#include "JointBreaker.h"

#include "PulleyJoint.h"

#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
// The impulse the joint applied over the last collision step it was solved in. A motor and the
// limit it drives into act along one axis, so only their difference is carried.
JointLoad ImpulseOf(const JPH::TwoBodyConstraint& joint)
{
    switch (joint.GetSubType())
    {
    case JPH::EConstraintSubType::Fixed:
    {
        const auto& fixed = static_cast<const JPH::FixedConstraint&>(joint);
        return { fixed.GetTotalLambdaPosition().Length(), fixed.GetTotalLambdaRotation().Length() };
    }
    case JPH::EConstraintSubType::Point:
        return { static_cast<const JPH::PointConstraint&>(joint).GetTotalLambdaPosition().Length() };
    case JPH::EConstraintSubType::Hinge:
    {
        const auto& hinge = static_cast<const JPH::HingeConstraint&>(joint);
        const JPH::Vector<2> across = hinge.GetTotalLambdaRotation();
        const float along = hinge.GetTotalLambdaRotationLimits() + hinge.GetTotalLambdaMotor();
        return { hinge.GetTotalLambdaPosition().Length(), JPH::Vec3(across[0], across[1], along).Length() };
    }
    case JPH::EConstraintSubType::Distance:
        return { std::abs(static_cast<const JPH::DistanceConstraint&>(joint).GetTotalLambdaPosition()) };
    case JPH::EConstraintSubType::Slider:
    {
        const auto& slider = static_cast<const JPH::SliderConstraint&>(joint);
        const JPH::Vector<2> across = slider.GetTotalLambdaPosition();
        const float along = slider.GetTotalLambdaPositionLimits() + slider.GetTotalLambdaMotor();
        return { JPH::Vec3(across[0], across[1], along).Length(), slider.GetTotalLambdaRotation().Length() };
    }
    case JPH::EConstraintSubType::SwingTwist:
    {
        // Friction is told about the second body's axes, and a limit about one the backend keeps to itself, so where
        // both act they are taken to push the same way: the load is never less than was carried.
        const auto& swing = static_cast<const JPH::SwingTwistConstraint&>(joint);
        const JPH::Vec3 friction = swing.GetTotalLambdaMotor();
        const float twist = std::abs(swing.GetTotalLambdaTwist()) + std::abs(friction.GetX());
        const float lean = std::hypot(swing.GetTotalLambdaSwingY(), swing.GetTotalLambdaSwingZ())
                         + std::hypot(friction.GetY(), friction.GetZ());
        return { swing.GetTotalLambdaPosition().Length(), std::hypot(twist, lean) };
    }
    case JPH::EConstraintSubType::SixDOF: // a driven pose: motors alone
    {
        const auto& driven = static_cast<const JPH::SixDOFConstraint&>(joint);
        return { driven.GetTotalLambdaMotorTranslation().Length(), driven.GetTotalLambdaMotorRotation().Length() };
    }
    case JPH::EConstraintSubType::User1:
        return { std::abs(static_cast<const PulleyJoint&>(joint).GetTotalLambda()) };
    default:
        return {};
    }
}
} // namespace

void JointBreaker::Watch(PhysicsConstraintId id, const JPH::TwoBodyConstraint& joint, const JointBreakLimits& limits,
                         uint64_t userData)
{
    if (std::isinf(limits.Force) && std::isinf(limits.Torque))
        return;
    Add({ .Report = { .Constraint = id, .UserData = userData }, .Joint = &joint, .Limits = limits });
}

void JointBreaker::Measure(const JPH::TwoBodyConstraint& joint)
{
    Add({ .Joint = &joint });
}

void JointBreaker::Add(Watched watched)
{
    Places[watched.Joint] = Joints.size();
    Joints.push_back(std::move(watched));
}

JointLoad JointBreaker::LoadOf(const JPH::TwoBodyConstraint& joint) const
{
    const auto place = Places.find(&joint);
    if (!Listening || place == Places.end() || !(StepSeconds > 0.0f))
        return {};
    const Watched& watched = Joints[place->second];
    return { watched.Impulse.Force / StepSeconds, watched.Impulse.Torque / StepSeconds };
}

void JointBreaker::Forget(const JPH::TwoBodyConstraint& joint)
{
    const auto place = Places.find(&joint);
    if (place == Places.end())
        return;
    // The last takes its place; what is solved in what order is decided by priority, not by this.
    const std::size_t at = place->second;
    Places.erase(place);
    if (at + 1 < Joints.size())
    {
        Joints[at] = std::move(Joints.back());
        Places[Joints[at].Joint] = at;
    }
    Joints.pop_back();
}

void JointBreaker::BeginStep(JPH::PhysicsSystem& system)
{
    BrokenInStep.clear();
    Listening = !Joints.empty() && system.GetNumActiveBodies(JPH::EBodyType::RigidBody) > 0;
    if (!Listening)
        return;
    StepSeconds = 0.0f;
    for (Watched& watched : Joints)
        watched.Impulse = {};
    system.AddStepListener(this);
}

void JointBreaker::OnStep(const JPH::PhysicsStepListenerContext& context)
{
    if (!context.mIsFirstStep)
        ReadLoads();
    CollisionStepSeconds = context.mDeltaTime;
    StepSeconds += context.mDeltaTime;
    // The joints the backend is about to solve. One whose bodies sleep, or wake during
    // the collision step, keeps the impulses of an earlier one.
    for (Watched& watched : Joints)
        watched.Solved = watched.Joint->IsActive();
}

void JointBreaker::EndStep(JPH::PhysicsSystem& system)
{
    if (!Listening)
        return;
    system.RemoveStepListener(this);
    ReadLoads();
    std::vector<const Watched*> over;
    for (const Watched& watched : Joints)
        if (watched.Over)
            over.push_back(&watched);
    std::ranges::sort(over, {}, [](const Watched* watched) { return watched->Joint->GetConstraintPriority(); });
    for (const Watched* watched : over)
        BrokenInStep.push_back(watched->Report);
}

void JointBreaker::ReadLoads()
{
    for (Watched& watched : Joints)
    {
        if (!watched.Solved)
            continue;
        const JointLoad impulse = ImpulseOf(*watched.Joint);
        watched.Impulse.Force += impulse.Force;
        watched.Impulse.Torque += impulse.Torque;
        watched.Over |= impulse.Force > watched.Limits.Force * CollisionStepSeconds
            || impulse.Torque > watched.Limits.Torque * CollisionStepSeconds;
        watched.Solved = false;
    }
}
