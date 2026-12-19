#include <physics/JointFaults.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <numbers>

namespace
{
constexpr float kHalfTurn = std::numbers::pi_v<float>;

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

JointFault FrameFault(bool usable)
{
    return usable ? JointFault::None : JointFault::Frame;
}

JointFault FaultOf(const JointBreakLimits& limits)
{
    return limits.Force >= 0.0f && limits.Torque >= 0.0f ? JointFault::None : JointFault::BreakLimit;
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

JointFault First(std::initializer_list<JointFault> faults)
{
    const auto found = std::ranges::find_if(faults, [](JointFault fault) { return fault != JointFault::None; });
    return found != faults.end() ? *found : JointFault::None;
}
} // namespace

JointFault FaultOf(const JointMotor& motor)
{
    return std::isfinite(motor.Target) && motor.MaxForce >= 0.0f && motor.Acceleration > 0.0f ? JointFault::None : JointFault::Motor;
}

JointFault FaultOf(const FixedConstraintDesc& desc)
{
    const float turn = desc.BInA.Rotation.LengthSquared();
    return First({ FrameFault(IsUsable(desc.BInA.Position) && std::isfinite(turn) && turn > 0.0f),
                   FaultOf(desc.Break) });
}

JointFault FaultOf(const BallConstraintDesc& desc)
{
    return First({ FrameFault(IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB)), FaultOf(desc.Break) });
}

JointFault FaultOf(const HingeConstraintDesc& desc)
{
    return First({ FrameFault(IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB)),
                   LimitsFault(desc.MinAngle, desc.MaxAngle), RoomFault(desc.MinAngle, desc.MaxAngle),
                   TurnFault(desc.MinAngle, desc.MaxAngle), FaultOf(desc.Motor), FaultOf(desc.Break) });
}

JointFault FaultOf(const DistanceConstraintDesc& desc)
{
    const bool usable = std::isfinite(desc.MinDistance) && desc.MinDistance >= 0.0f && desc.MaxDistance >= 0.0f;
    return First({ FrameFault(IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB)),
                   usable ? JointFault::None : JointFault::Distance,
                   desc.MinDistance <= desc.MaxDistance ? JointFault::None : JointFault::LimitsReversed,
                   FaultOf(desc.Break) });
}

JointFault FaultOf(const SliderConstraintDesc& desc)
{
    return First({ FrameFault(IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB)),
                   LimitsFault(desc.MinPosition, desc.MaxPosition), RoomFault(desc.MinPosition, desc.MaxPosition),
                   FaultOf(desc.Motor), FaultOf(desc.Break) });
}

JointFault FaultOf(const SwingTwistConstraintDesc& desc)
{
    const bool leans = desc.MaxSwing >= 0.0f && desc.MaxSwing <= kHalfTurn;
    return First({ FrameFault(IsUsable(desc.FrameInA) && IsUsable(desc.FrameInB)),
                   leans ? JointFault::None : JointFault::LimitsTooWide, LimitsFault(desc.MinTwist, desc.MaxTwist),
                   TurnFault(desc.MinTwist, desc.MaxTwist), FaultOf(desc.Break) });
}

JointFault FaultOf(const PulleyConstraintDesc& desc)
{
    return First({ FrameFault(IsUsable(desc.AnchorInA) && IsUsable(desc.AnchorInB) && IsUsable(desc.WorldPointA)
                              && IsUsable(desc.WorldPointB)),
                   std::isfinite(desc.Ratio) && desc.Ratio > 0.0f ? JointFault::None : JointFault::Ratio,
                   std::isfinite(desc.Length) && desc.Length > 0.0f ? JointFault::None : JointFault::RopeLength,
                   FaultOf(desc.Break) });
}

std::string_view DescribeJointFault(JointFault fault)
{
    static constexpr std::array<std::string_view, 12> kText = {
        "Nothing is wrong with it.",
        "It needs two different ends, and one of them has to be a dynamic body.",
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
    };
    return kText[static_cast<std::size_t>(fault)];
}
