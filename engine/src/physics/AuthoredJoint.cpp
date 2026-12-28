#include <physics/AuthoredJoint.h>

#include <math/geometry/3d/Transform3d.h>

#include <limits>

namespace
{
struct HeldEnd
{
    JointEnd Tied;
    KeptPose Joint;
    Vec3d Anchor;

    [[nodiscard]] JointFrame Frame() const
    {
        return { .Anchor = Joint.Position,
                 .Axis = Joint.Rotation.RotateVector(Vec3d::Up()),
                 .Normal = Joint.Rotation.RotateVector(Vec3d::Right()) };
    }

    // Both ends read in the joint's space stand as they were placed, wherever they are now.
    [[nodiscard]] Vec3d AnchorAsPlaced() const
    {
        return Joint.Rotation.Conjugate().RotateVector(Anchor - Joint.Position);
    }
};

HeldEnd Hold(const JointEndNow& end, const Transform3f& placed, const KeptPose& within, const Vec3d& offset)
{
    if (end.Tied.IsWorld)
        return { end.Tied, KeepPose(placed.Position, placed.Rotation), placed.TransformPoint(offset) };
    return { end.Tied, within, Transform3f(Vec3d::Zero(), Quatf::Identity(), end.Scale).TransformVector(offset) };
}

float AsPlacedWhenZero(float authored, float placed)
{
    return authored == 0.0f ? placed : authored;
}

float NoLimitWhenZero(float authored)
{
    return authored == 0.0f ? std::numeric_limits<float>::infinity() : authored;
}

BodyTransform PoseOfBInA(const KeptPose& inA, const KeptPose& inB)
{
    const Quatf turn = (inA.Rotation * inB.Rotation.Conjugate()).Normalized();
    return { inA.Position - turn.RotateVector(inB.Position), turn };
}
} // namespace

JointMotor MotorOf(const PhysicsJoint& joint)
{
    return { .Mode = joint.MotorMode,
             .Target = joint.MotorTarget,
             .MaxForce = NoLimitWhenZero(joint.MotorMaxForce),
             .Acceleration = NoLimitWhenZero(joint.MotorAcceleration) };
}

JointDesc DescribeJoint(const PhysicsJoint& joint, const JointEndNow& a, const JointEndNow& b, const Vec3d& scale)
{
    const Transform3f placed(joint.Placed.Position, joint.Placed.Rotation, scale);
    const HeldEnd endA = Hold(a, placed, joint.InA, joint.OffsetA);
    const HeldEnd endB = Hold(b, placed, joint.InB, joint.OffsetB);
    const JointBreakLimits breaks{ NoLimitWhenZero(joint.BreakForce), NoLimitWhenZero(joint.BreakTorque) };
    switch (joint.Kind)
    {
    case JointKind::Fixed:
        return FixedConstraintDesc{ .A = endA.Tied,
                                    .B = endB.Tied,
                                    .BInA = PoseOfBInA(endA.Joint, endB.Joint),
                                    .Break = breaks };
    case JointKind::Ball:
        return BallConstraintDesc{ .A = endA.Tied,
                                   .B = endB.Tied,
                                   .AnchorInA = endA.Joint.Position,
                                   .AnchorInB = endB.Joint.Position,
                                   .Friction = joint.Friction,
                                   .Break = breaks };
    case JointKind::Hinge:
        return HingeConstraintDesc{ .A = endA.Tied,
                                    .B = endB.Tied,
                                    .FrameInA = endA.Frame(),
                                    .FrameInB = endB.Frame(),
                                    .MinAngle = joint.MinAngle,
                                    .MaxAngle = joint.MaxAngle,
                                    .Motor = MotorOf(joint),
                                    .Friction = joint.Friction,
                                    .Break = breaks };
    case JointKind::Distance:
    {
        const float apart = (endA.AnchorAsPlaced() - endB.AnchorAsPlaced()).Magnitude();
        return DistanceConstraintDesc{ .A = endA.Tied,
                                       .B = endB.Tied,
                                       .AnchorInA = endA.Anchor,
                                       .AnchorInB = endB.Anchor,
                                       .MinDistance = joint.MinDistance,
                                       .MaxDistance = AsPlacedWhenZero(joint.MaxDistance, apart),
                                       .Break = breaks };
    }
    case JointKind::Slider:
        return SliderConstraintDesc{ .A = endA.Tied,
                                     .B = endB.Tied,
                                     .FrameInA = endA.Frame(),
                                     .FrameInB = endB.Frame(),
                                     .MinPosition = joint.MinPosition,
                                     .MaxPosition = joint.MaxPosition,
                                     .Motor = MotorOf(joint),
                                     .Friction = joint.Friction,
                                     .Break = breaks };
    case JointKind::SwingTwist:
        return SwingTwistConstraintDesc{ .A = endA.Tied,
                                         .B = endB.Tied,
                                         .FrameInA = endA.Frame(),
                                         .FrameInB = endB.Frame(),
                                         .MaxSwing = joint.MaxSwing,
                                         .MaxSwingAcross = joint.MaxSwingAcross,
                                         .MinTwist = joint.MinTwist,
                                         .MaxTwist = joint.MaxTwist,
                                         .Friction = joint.Friction,
                                         .Break = breaks };
    case JointKind::Pulley:
        break;
    }
    const Vec3d secondWheel = Transform3f(Vec3d::Zero(), Quatf::Identity(), scale).TransformVector(joint.SecondWheel);
    const float taut = endA.AnchorAsPlaced().Magnitude()
        + joint.Ratio * (endB.AnchorAsPlaced() - secondWheel).Magnitude();
    return PulleyConstraintDesc{ .A = endA.Tied,
                                 .B = endB.Tied,
                                 .AnchorInA = endA.Anchor,
                                 .AnchorInB = endB.Anchor,
                                 .WorldPointA = joint.Placed.Position,
                                 .WorldPointB = placed.TransformPoint(joint.SecondWheel),
                                 .Ratio = joint.Ratio,
                                 .Length = AsPlacedWhenZero(joint.RopeLength, taut),
                                 .Break = breaks };
}

JointFault FaultOf(const JointDesc& desc)
{
    return std::visit([](const auto& kind) { return FaultOf(kind); }, desc);
}

KeptPose KeepPose(const Vec3d& position, const Quatf& rotation)
{
    return { .Known = true, .Position = position, .Rotation = rotation.Normalized() };
}

KeptPose PoseWithin(const KeptPose& placed, const Vec3d& endPosition, const Quatf& endRotation)
{
    const Quatf back = endRotation.Normalized().Conjugate();
    return KeepPose(back.RotateVector(placed.Position - endPosition), back * placed.Rotation);
}
