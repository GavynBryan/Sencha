#include "JointBreaker.h"

#include "PulleyJoint.h"

#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <algorithm>
#include <cmath>

namespace
{
struct JointImpulse
{
    float Linear = 0.0f;
    float Angular = 0.0f;
};

// What the joint applied over the last collision step it was solved in. A motor and the
// limit it drives into act along one axis, so only their difference is carried.
JointImpulse ImpulseOf(const JPH::TwoBodyConstraint& joint)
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
        const auto& swing = static_cast<const JPH::SwingTwistConstraint&>(joint);
        return { swing.GetTotalLambdaPosition().Length(),
                 JPH::Vec3(swing.GetTotalLambdaTwist(), swing.GetTotalLambdaSwingY(), swing.GetTotalLambdaSwingZ())
                     .Length() };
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
    Breakables.push_back({ .Report = { .Constraint = id, .UserData = userData }, .Joint = &joint, .Limits = limits });
}

void JointBreaker::Forget(const JPH::TwoBodyConstraint& joint)
{
    std::erase_if(Breakables, [&joint](const Breakable& breakable) { return breakable.Joint == &joint; });
}

void JointBreaker::BeginStep(JPH::PhysicsSystem& system)
{
    BrokenInStep.clear();
    Listening = !Breakables.empty() && system.GetNumActiveBodies(JPH::EBodyType::RigidBody) > 0;
    if (Listening)
        system.AddStepListener(this);
}

void JointBreaker::OnStep(const JPH::PhysicsStepListenerContext& context)
{
    if (!context.mIsFirstStep)
        ReadLoads();
    CollisionStepSeconds = context.mDeltaTime;
    // The joints the backend is about to solve. One whose bodies sleep, or wake during
    // the collision step, keeps the impulses of an earlier one.
    for (Breakable& breakable : Breakables)
        breakable.Solved = breakable.Joint->IsActive();
}

void JointBreaker::EndStep(JPH::PhysicsSystem& system)
{
    if (!Listening)
        return;
    system.RemoveStepListener(this);
    ReadLoads();
    std::vector<const Breakable*> over;
    for (const Breakable& breakable : Breakables)
        if (breakable.Over)
            over.push_back(&breakable);
    std::ranges::sort(over, {}, [](const Breakable* breakable) { return breakable->Joint->GetConstraintPriority(); });
    for (const Breakable* breakable : over)
        BrokenInStep.push_back(breakable->Report);
}

void JointBreaker::ReadLoads()
{
    for (Breakable& breakable : Breakables)
    {
        if (!breakable.Solved)
            continue;
        const JointImpulse impulse = ImpulseOf(*breakable.Joint);
        breakable.Over |= impulse.Linear > breakable.Limits.Force * CollisionStepSeconds
            || impulse.Angular > breakable.Limits.Torque * CollisionStepSeconds;
        breakable.Solved = false;
    }
}
