#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbResult.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <physics/components/PhysicsJoint.h>

#include <array>
#include <cstdint>
#include <optional>

class JointBinding;
class World;

enum class JointMotorRefusal : std::uint8_t
{
    None,
    NoMotor,
    OutOfRange,
};

template <>
struct EnumSchema<JointMotorRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ JointMotorRefusal::None, "none" },
        EnumValue{ JointMotorRefusal::NoMotor, "no_motor", "No motor", "Only a hinge and a slider have one." },
        EnumValue{ JointMotorRefusal::OutOfRange, "out_of_range", "Out of range", "No motor can have that target or strength." },
    };
};

class JointOperations
{
public:
    JointOperations(World& entities, JointBinding& joints)
        : Entities(&entities)
        , Joints(&joints)
    {
    }

    SENCHA_VERB("joint.set_motor")
    SENCHA_LABEL("Drive joint")
    SENCHA_PHRASE("Drive {joint}'s motor: {mode} {target}")
    SENCHA_CATEGORY("Physics")
    SENCHA_REFUSES("no_motor,out_of_range")
    SENCHA_DESCRIPTION("Sets the motor of a hinge or a slider. It stays as set, through a save too.")
    VerbRefusal<JointMotorRefusal> SetMotor(
        SENCHA_TARGET("joint", PhysicsJoint) SENCHA_LABEL("Joint") SENCHA_DESCRIPTION("The joint entity, not what it holds.")
            EntityId joint,
        SENCHA_ARG("mode") SENCHA_LABEL("Motor") JointMotorMode mode,
        SENCHA_ARG("target") SENCHA_LABEL("Target")
            SENCHA_DESCRIPTION("Degrees on a hinge and metres on a slider, a second when it is driven at a speed.")
                float target = 0.0f,
        SENCHA_ARG("strength") SENCHA_LABEL("Strength")
            SENCHA_DESCRIPTION("The most it pushes with, in newton metres or newtons; zero is as hard as it needs to. Left out, it stays.")
                SENCHA_MIN(0) std::optional<float> strength = std::nullopt);

    SENCHA_LEASE("joint.motor_hold")
    SENCHA_LABEL("Hold joint motor")
    SENCHA_PHRASE("Hold {joint}'s motor: {mode} {target}")
    SENCHA_CATEGORY("Physics")
    SENCHA_REFUSES("no_motor,out_of_range")
    SENCHA_DESCRIPTION("Drives a hinge or a slider while held, over its own motor, which takes over again when it is "
                       "let go. The latest to hold a joint drives it.")
    VerbRefusal<JointMotorRefusal> HoldMotor(
        const VerbInvocation& invocation,
        SENCHA_TARGET("joint", PhysicsJoint) SENCHA_LABEL("Joint") SENCHA_DESCRIPTION("The joint entity, not what it holds.")
            EntityId joint,
        SENCHA_ARG("mode") SENCHA_LABEL("Motor") JointMotorMode mode,
        SENCHA_ARG("target") SENCHA_LABEL("Target")
            SENCHA_DESCRIPTION("Degrees on a hinge and metres on a slider, a second when it is driven at a speed.")
                float target = 0.0f,
        SENCHA_ARG("strength") SENCHA_LABEL("Strength")
            SENCHA_DESCRIPTION("The most it pushes with, in newton metres or newtons; zero is as hard as it needs to. Left out, it is the joint's own.")
                SENCHA_MIN(0) std::optional<float> strength = std::nullopt);
    SENCHA_LEASE_RELEASE("joint.motor_hold")
    VerbAdmission LetMotorGo(const VerbInvocation& invocation);

    SENCHA_QUERY("joint.position")
    SENCHA_LABEL("Joint position")
    SENCHA_PHRASE("{joint}'s position")
    SENCHA_CATEGORY("Physics")
    SENCHA_DESCRIPTION("How far a hinge has turned, in degrees, or a slider has moved, in metres, from where it was "
                       "placed. No answer for another kind, a broken joint, or one whose ends are not here.")
    std::optional<float> Position(SENCHA_TARGET("joint", PhysicsJoint) SENCHA_LABEL("Joint") EntityId joint) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    [[nodiscard]] const PhysicsJoint* JointOn(EntityId entity) const;

    World* Entities;
    JointBinding* Joints;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/JointVerbs.sencha.h>
#endif
