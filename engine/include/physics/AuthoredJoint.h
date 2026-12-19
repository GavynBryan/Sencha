#pragma once

#include <physics/JointFaults.h>
#include <physics/PhysicsConstraintTypes.h>
#include <physics/components/PhysicsJoint.h>

#include <variant>

// What PhysicsWorld is asked to make for a PhysicsJoint. The binding makes it and the
// editor checks it, from the same component.
using JointDesc = std::variant<FixedConstraintDesc, BallConstraintDesc, HingeConstraintDesc, DistanceConstraintDesc,
                               SliderConstraintDesc, SwingTwistConstraintDesc, PulleyConstraintDesc>;

// One end as it is now. Its scale reaches the offset a distance joint or a pulley ties at.
struct JointEndNow
{
    JointEnd Tied{};
    Vec3d Scale = Vec3d::One();
};

// `joint` with its kept poses known. `scale` is the joint entity's.
[[nodiscard]] JointDesc DescribeJoint(const PhysicsJoint& joint, const JointEndNow& a, const JointEndNow& b,
                                      const Vec3d& scale);
[[nodiscard]] JointFault FaultOf(const JointDesc& desc);
[[nodiscard]] JointMotor MotorOf(const PhysicsJoint& joint);

// Where the joint stands in the world, as a body's space: no scale.
[[nodiscard]] KeptPose KeepPose(const Vec3d& position, const Quatf& rotation);
// The joint as placed, in the space of an end standing at `end`.
[[nodiscard]] KeptPose PoseWithin(const KeptPose& placed, const Vec3d& endPosition, const Quatf& endRotation);
