#include <physics/JointVerbs.h>

#include <ecs/World.h>
#include <math/Angle.h>
#include <physics/AuthoredJoint.h>
#include <physics/JointBinding.h>

VerbRefusal<JointMotorRefusal> JointOperations::SetMotor(EntityId joint, JointMotorMode mode, float target,
                                                         std::optional<float> strength)
{
    const World& reader = *Entities;
    const PhysicsJoint* now = reader.IsRegistered<PhysicsJoint>() ? reader.TryGet<PhysicsJoint>(joint) : nullptr;
    if (now == nullptr || !HasMotor(now->Kind))
        return JointMotorRefusal::NoMotor;
    PhysicsJoint wanted = *now;
    wanted.MotorMode = mode;
    wanted.MotorTarget = wanted.Kind == JointKind::Hinge ? ToRadians(target) : target;
    wanted.MotorMaxForce = strength.value_or(wanted.MotorMaxForce);
    if (FaultOf(MotorOf(wanted)) != JointFault::None)
        return JointMotorRefusal::OutOfRange;
    *Entities->TryGet<PhysicsJoint>(joint) = wanted;
    return JointMotorRefusal::None;
}

std::optional<float> JointOperations::Position(EntityId joint) const
{
    const World& reader = *Entities;
    const PhysicsJoint* made = reader.IsRegistered<PhysicsJoint>() ? reader.TryGet<PhysicsJoint>(joint) : nullptr;
    const std::optional<float> position = made != nullptr ? Joints->PositionOf(joint) : std::nullopt;
    return position && made->Kind == JointKind::Hinge ? std::optional(ToDegrees(*position)) : position;
}
