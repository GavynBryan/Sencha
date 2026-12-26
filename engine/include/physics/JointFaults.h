#pragma once

#include <physics/PhysicsConstraintTypes.h>

#include <cstdint>
#include <string_view>

// Why PhysicsWorld would refuse to make a joint.
enum class JointFault : uint8_t
{
    None,
    Ends,
    Frame,
    LimitsReversed,
    LimitsMissZero,
    LimitsTooWide,
    NoRoom,
    Distance,
    Ratio,
    RopeLength,
    Motor,
    BreakLimit,
    Friction,
};

// What is wrong with a description apart from its ends, which PhysicsWorld::CanJoin answers for.
[[nodiscard]] JointFault FaultOf(const JointMotor& motor);
[[nodiscard]] JointFault FaultOf(const FixedConstraintDesc& desc);
[[nodiscard]] JointFault FaultOf(const BallConstraintDesc& desc);
[[nodiscard]] JointFault FaultOf(const HingeConstraintDesc& desc);
[[nodiscard]] JointFault FaultOf(const DistanceConstraintDesc& desc);
[[nodiscard]] JointFault FaultOf(const SliderConstraintDesc& desc);
[[nodiscard]] JointFault FaultOf(const SwingTwistConstraintDesc& desc);
[[nodiscard]] JointFault FaultOf(const PulleyConstraintDesc& desc);

// A sentence for a log or a designer.
[[nodiscard]] std::string_view DescribeJointFault(JointFault fault);
