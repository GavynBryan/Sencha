#include <physics/JointFaults.h>

#include "DescriptionFaults.h"

#include <cmath>
#include <iterator>
#include <numbers>

namespace
{
constexpr float kHalfTurn = std::numbers::pi_v<float>;

bool IsUsable(const JointFrame& frame)
{
    constexpr float smallestSqr = 1e-12f;
    const Vec3d side = frame.Axis.Cross(frame.Normal);
    return IsUsable(frame.Anchor) && IsUsable(frame.Axis) && IsUsable(frame.Normal) && IsUsable(side)
        && frame.Axis.SqrMagnitude() > smallestSqr && frame.Normal.SqrMagnitude() > smallestSqr
        && side.SqrMagnitude() > 1e-6f * frame.Axis.SqrMagnitude() * frame.Normal.SqrMagnitude();
}

JointFault FrameFault(bool usable)
{
    return usable ? JointFault::None : JointFault::Frame;
}

JointFault FaultOf(const JointBreakLimits& limits)
{
    return limits.Force >= 0.0f && limits.Torque >= 0.0f ? JointFault::None : JointFault::BreakLimit;
}

JointFault FrictionFault(float friction)
{
    return std::isfinite(friction) && friction >= 0.0f ? JointFault::None : JointFault::Friction;
}

// Zero is where the ends' frames agree, so limits that leave it out hold no pose the joint was made at.
JointFault LimitsFault(float min, float max)
{
    if (min > max)
        return JointFault::LimitsReversed;
    return min <= 0.0f && max >= 0.0f ? JointFault::None : JointFault::LimitsMissZero;
}

JointFault RoomFault(float min, float max)
{
    return min < max ? JointFault::None : JointFault::NoRoom;
}

JointFault TurnFault(float min, float max)
{
    return min >= -kHalfTurn && max <= kHalfTurn ? JointFault::None : JointFault::LimitsTooWide;
}

JointFault LeanFault(float most)
{
    return most >= 0.0f && most <= kHalfTurn ? JointFault::None : JointFault::LimitsTooWide;
}
} // namespace

JointFault FaultOf(const JointMotor& motor)
{
    return std::isfinite(motor.Target) && motor.MaxForce >= 0.0f && motor.Acceleration > 0.0f ? JointFault::None : JointFault::Motor;
}

JointFault FaultOf(const FixedConstraintDesc& desc)
{
    const float turn = desc.BInA.Rotation.LengthSquared();
    return FirstFault({ FrameFault(IsUsable(desc.BInA.Position) && std::isfinite(turn) && turn > 0.0f),
                        FaultOf(desc.Break) });
}

JointFault FaultOf(const BallConstraintDesc& desc)
{
    return FirstFault({ FrameFault(IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB)), FrictionFault(desc.Friction),
                        FaultOf(desc.Break) });
}

JointFault FaultOf(const HingeConstraintDesc& desc)
{
    return FirstFault({ FrameFault(IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB)),
                        LimitsFault(desc.MinAngle, desc.MaxAngle), RoomFault(desc.MinAngle, desc.MaxAngle),
                        TurnFault(desc.MinAngle, desc.MaxAngle), FaultOf(desc.Motor), FrictionFault(desc.Friction),
                        FaultOf(desc.Break) });
}

JointFault FaultOf(const DistanceConstraintDesc& desc)
{
    const bool usable = std::isfinite(desc.MinDistance) && desc.MinDistance >= 0.0f && desc.MaxDistance >= 0.0f;
    return FirstFault({ FrameFault(IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB)),
                        usable ? JointFault::None : JointFault::Distance,
                        desc.MinDistance <= desc.MaxDistance ? JointFault::None : JointFault::LimitsReversed,
                        FaultOf(desc.Break) });
}

JointFault FaultOf(const SliderConstraintDesc& desc)
{
    return FirstFault({ FrameFault(IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB)),
                        LimitsFault(desc.MinPosition, desc.MaxPosition), RoomFault(desc.MinPosition, desc.MaxPosition),
                        FaultOf(desc.Motor), FrictionFault(desc.Friction), FaultOf(desc.Break) });
}

JointFault FaultOf(const SwingTwistConstraintDesc& desc)
{
    return FirstFault({ FrameFault(IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB)),
                        LeanFault(desc.MaxSwing), LeanFault(desc.MaxSwingAcross), LimitsFault(desc.MinTwist, desc.MaxTwist),
                        TurnFault(desc.MinTwist, desc.MaxTwist), FrictionFault(desc.Friction), FaultOf(desc.Break) });
}

JointFault FaultOf(const PulleyConstraintDesc& desc)
{
    return FirstFault({ FrameFault(IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB) && IsUsable(desc.WorldPointA)
                                   && IsUsable(desc.WorldPointB)),
                        std::isfinite(desc.Ratio) && desc.Ratio > 0.0f ? JointFault::None : JointFault::Ratio,
                        std::isfinite(desc.Length) && desc.Length > 0.0f ? JointFault::None : JointFault::RopeLength,
                        FaultOf(desc.Break) });
}

std::string_view DescribeJointFault(JointFault fault)
{
    static constexpr std::string_view kText[] = {
        "Nothing is wrong with it.",
        "It needs two different ends, and one of them has to be a dynamic body.",
        "One end is debris, which each machine simulates for itself, and the other is a body they share.",
        "Where it holds its ends is not a usable place or direction.",
        "The lower limit is above the upper one.",
        "The limits leave out zero, which is how the joint stands as placed.",
        "A limit is outside what an angle can be: half a turn either way.",
        "The limits leave no room to move. Use a fixed joint to hold both ends still.",
        "A distance is below zero.",
        "The ratio has to be above zero.",
        "The rope has no length.",
        "The motor's target or strength is not a usable number.",
        "A break limit is below zero.",
        "The grip is below zero, or is not a number.",
    };
    static_assert(std::size(kText) == static_cast<std::size_t>(JointFault::Friction) + 1, "a sentence for every fault");
    return kText[static_cast<std::size_t>(fault)];
}
