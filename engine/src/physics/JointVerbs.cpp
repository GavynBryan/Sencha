#include <physics/JointVerbs.h>

#include <ecs/World.h>
#include <math/Angle.h>
#include <physics/AuthoredJoint.h>
#include <physics/JointBinding.h>

namespace
{
// The joint as it would be with the motor asked for, or why it cannot have it. `target` is in degrees on a hinge
// and metres on a slider.
JointMotorRefusal WithMotor(const PhysicsJoint* now, JointMotorMode mode, float target,
                            std::optional<float> strength, PhysicsJoint& driven)
{
    if (now == nullptr || !HasMotor(now->Kind))
        return JointMotorRefusal::NoMotor;
    driven = *now;
    driven.MotorMode = mode;
    driven.MotorTarget = driven.Kind == JointKind::Hinge ? ToRadians(target) : target;
    driven.MotorMaxForce = strength.value_or(driven.MotorMaxForce);
    return FaultOf(MotorOf(driven)) == JointFault::None ? JointMotorRefusal::None : JointMotorRefusal::OutOfRange;
}
} // namespace

const PhysicsJoint* JointOperations::JointOn(EntityId entity) const
{
    const World& reader = *Entities;
    return reader.IsRegistered<PhysicsJoint>() ? reader.TryGet<PhysicsJoint>(entity) : nullptr;
}

VerbRefusal<JointMotorRefusal> JointOperations::SetMotor(EntityId joint, JointMotorMode mode, float target,
                                                         std::optional<float> strength)
{
    PhysicsJoint driven;
    const JointMotorRefusal refused = WithMotor(JointOn(joint), mode, target, strength, driven);
    if (refused == JointMotorRefusal::None)
        *Entities->TryGet<PhysicsJoint>(joint) = driven;
    return refused;
}

VerbRefusal<JointMotorRefusal> JointOperations::HoldMotor(const VerbInvocation& invocation, EntityId joint,
                                                          JointMotorMode mode, float target,
                                                          std::optional<float> strength)
{
    PhysicsJoint driven;
    const JointMotorRefusal refused = WithMotor(JointOn(joint), mode, target, strength, driven);
    if (refused == JointMotorRefusal::None)
        Joints->HoldMotor(joint, invocation.Owner, MotorOf(driven));
    return refused;
}

VerbAdmission JointOperations::LetMotorGo(const VerbInvocation& invocation)
{
    Joints->LetMotorGo(invocation.Owner);
    return VerbAdmission::Accepted;
}

std::optional<float> JointOperations::Position(EntityId joint) const
{
    const PhysicsJoint* made = JointOn(joint);
    const std::optional<float> position = made != nullptr ? Joints->PositionOf(joint) : std::nullopt;
    return position && made->Kind == JointKind::Hinge ? std::optional(ToDegrees(*position)) : position;
}
