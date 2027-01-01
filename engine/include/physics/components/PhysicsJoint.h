#pragma once

#include <core/metadata/EnumSchema.h>
#include <core/metadata/Field.h>
#include <core/metadata/TypeSchema.h>
#include <ecs/ComponentAnnotations.h>
#include <math/MathSchemas.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <physics/PhysicsConstraintTypes.h>
#include <world/identity/PersistableRef.h>

#include <array>
#include <cstdint>
#include <numbers>
#include <string_view>
#include <tuple>

enum class JointKind : uint8_t
{
    Fixed,
    Ball,
    Hinge,
    Distance,
    Slider,
    SwingTwist,
    Pulley,
};

template <>
struct EnumSchema<JointKind>
{
    static constexpr std::array Values = {
        EnumValue{ JointKind::Fixed, "fixed", "Fixed", "Holds the two ends as they were placed." },
        EnumValue{ JointKind::Ball, "ball", "Ball", "Holds a point and leaves every turn free." },
        EnumValue{ JointKind::Hinge, "hinge", "Hinge", "Turns about one axis: a door, a lever." },
        EnumValue{ JointKind::Distance, "distance", "Distance", "Keeps two points within two distances of each other: a rope, a rod." },
        EnumValue{ JointKind::Slider, "slider", "Slider", "Moves along one axis and never turns: a lift, a piston." },
        EnumValue{ JointKind::SwingTwist, "swing_twist", "Swing and twist", "Leans within a cone and turns within limits: a lamp that must not spin." },
        EnumValue{ JointKind::Pulley, "pulley", "Pulley", "A rope over two wheels: one end goes down as the other goes up." },
    };
};

template <>
struct EnumSchema<JointMotorMode>
{
    static constexpr std::array Values = {
        EnumValue{ JointMotorMode::Off, "off", "Off", "Moves freely." },
        EnumValue{ JointMotorMode::Velocity, "velocity", "Speed", "Driven at a speed. Zero is a brake." },
        EnumValue{ JointMotorMode::Position, "position", "Position", "Driven to an angle or a position and held there." },
    };
};

// Unknown until the thing it is measured from was first there.
struct KeptPose
{
    bool Known = false;
    Vec3d Position = Vec3d::Zero();
    Quatf Rotation = Quatf::Identity();

    friend bool operator==(const KeptPose&, const KeptPose&) = default;
};

template <>
struct TypeSchema<KeptPose>
{
    static constexpr std::string_view Name = "KeptPose";

    static auto Fields()
    {
        const KeptPose defaults;
        return std::tuple{
            MakeField("known", &KeptPose::Known).Default(defaults.Known),
            MakeField("position", &KeptPose::Position).Default(defaults.Position),
            MakeField("rotation", &KeptPose::Rotation).Default(defaults.Rotation),
        };
    }
};

// Ties two bodies, or one and the world, together where this entity stands: its up is the axis
// and its right is where an angle reads zero. docs/physics/rigid-bodies.md, "Authored joints".
struct SENCHA_COMPONENT("sencha.physics.joint")
       SENCHA_SCHEMA("PhysicsJoint")
       SENCHA_SCENE_CHUNK("PJNT")
       SENCHA_SAVED
       SENCHA_PLACEABLE("Joint")
       SENCHA_PLACE_ICON("pivot")
PhysicsJoint
{
    SENCHA_FIELD("kind")
    JointKind Kind = JointKind::Hinge;

    SENCHA_FIELD("a")
    SENCHA_LABEL("End A")
    SENCHA_TOOLTIP("What the other end moves against, such as a door's frame. None is the world. A joint does not pass through a portal.")
    PersistableRef A{};

    SENCHA_FIELD("b")
    SENCHA_LABEL("End B")
    SENCHA_TOOLTIP("What moves, such as a door. None is the world. A joint does not pass through a portal.")
    PersistableRef B{};

    SENCHA_FIELD("ends_collide")
    SENCHA_TOOLTIP("The two ends push each other apart. Leave it off for a door, which overlaps its frame.")
    bool EndsCollide = false;

    SENCHA_FIELD("min_angle")
    SENCHA_LABEL("Lowest angle")
    SENCHA_DEGREES
    SENCHA_TOOLTIP("How far a hinge turns against its axis, from zero to -180.")
    float MinAngle = -std::numbers::pi_v<float>;

    SENCHA_FIELD("max_angle")
    SENCHA_LABEL("Highest angle")
    SENCHA_DEGREES
    SENCHA_TOOLTIP("How far a hinge turns about its axis, from zero to 180.")
    float MaxAngle = std::numbers::pi_v<float>;

    SENCHA_FIELD("min_position")
    SENCHA_LABEL("Lowest position")
    SENCHA_TOOLTIP("Metres a slider moves back along its axis, zero or below.")
    float MinPosition = 0.0f;

    SENCHA_FIELD("max_position")
    SENCHA_LABEL("Highest position")
    SENCHA_TOOLTIP("Metres a slider moves along its axis, zero or above.")
    float MaxPosition = 1.0f;

    SENCHA_FIELD("max_swing")
    SENCHA_LABEL("Leans side to side")
    SENCHA_DEGREES
    SENCHA_TOOLTIP("How far a swing and twist joint leans from its axis toward the joint's own right or left. It is the width of the drawn cone on those sides. Turn the joint about its axis to turn the cone.")
    float MaxSwing = std::numbers::pi_v<float> / 4.0f;

    SENCHA_FIELD("max_swing_across")
    SENCHA_LABEL("Leans forward and back")
    SENCHA_DEGREES
    SENCHA_TOOLTIP("How far it leans toward the joint's own front or back. Between the two the cone is an oval. Set both the same for a round one.")
    float MaxSwingAcross = std::numbers::pi_v<float> / 4.0f;

    SENCHA_FIELD("min_twist")
    SENCHA_LABEL("Lowest twist")
    SENCHA_DEGREES
    SENCHA_TOOLTIP("How far it turns against its axis, from zero to -180.")
    float MinTwist = 0.0f;

    SENCHA_FIELD("max_twist")
    SENCHA_LABEL("Highest twist")
    SENCHA_DEGREES
    SENCHA_TOOLTIP("How far it turns about its axis, from zero to 180.")
    float MaxTwist = 0.0f;

    SENCHA_FIELD("offset_a")
    SENCHA_LABEL("Point on A")
    SENCHA_TOOLTIP("Where a distance joint or a pulley ties the first end, in that entity's space; in the joint's own when the end is the world.")
    Vec3d OffsetA = Vec3d::Zero();

    SENCHA_FIELD("offset_b")
    SENCHA_LABEL("Point on B")
    SENCHA_TOOLTIP("Where a distance joint or a pulley ties the second end, in that entity's space; in the joint's own when the end is the world.")
    Vec3d OffsetB = Vec3d::Zero();

    SENCHA_FIELD("min_distance")
    SENCHA_LABEL("Shortest")
    SENCHA_TOOLTIP("Metres the two points stay at least apart. Zero is no shortest distance, so a rope may go slack. For a rod, set this and the longest to one number.")
    float MinDistance = 0.0f;

    SENCHA_FIELD("max_distance")
    SENCHA_LABEL("Longest")
    SENCHA_TOOLTIP("Metres the two points may be apart. Zero is as placed.")
    float MaxDistance = 0.0f;

    SENCHA_FIELD("second_wheel")
    SENCHA_LABEL("Second wheel")
    SENCHA_TOOLTIP("Where a pulley's second wheel is, in the joint's own space. The first is where the joint stands.")
    Vec3d SecondWheel = Vec3d(2.0f, 0.0f, 0.0f);

    SENCHA_FIELD("ratio")
    SENCHA_TOOLTIP("How many metres the first end moves for each metre the second one does.")
    float Ratio = 1.0f;

    SENCHA_FIELD("rope_length")
    SENCHA_LABEL("Rope length")
    SENCHA_TOOLTIP("Metres of rope from the first end to its wheel, and from the second to its own times the ratio. Zero is as placed, with the rope taut.")
    float RopeLength = 0.0f;

    SENCHA_FIELD("friction")
    SENCHA_LABEL("Grip")
    SENCHA_TOOLTIP("How hard it resists moving, so that what hangs from it stops swinging and rests: newton metres, and newtons on a slider. Start with half the kilograms times the metres it hangs below the joint. A 5 kilogram lamp half a metre down takes 1.25 and is still in about 4 seconds, where at zero it swings for a minute. Too much holds it off straight.")
    float Friction = 0.0f;

    SENCHA_FIELD("motor")
    SENCHA_TOOLTIP("What drives a hinge or a slider.")
    JointMotorMode MotorMode = JointMotorMode::Off;

    SENCHA_FIELD("motor_target")
    SENCHA_LABEL("Motor target")
    SENCHA_TOOLTIP("Radians on a hinge and metres on a slider, a second when the motor is driven at a speed.")
    float MotorTarget = 0.0f;

    SENCHA_FIELD("motor_max_force")
    SENCHA_LABEL("Motor strength")
    SENCHA_TOOLTIP("The most it pushes with: newton metres on a hinge, newtons on a slider. Zero is as hard as it needs to.")
    float MotorMaxForce = 0.0f;

    SENCHA_FIELD("motor_acceleration")
    SENCHA_LABEL("Motor acceleration")
    SENCHA_TOOLTIP("How quickly a motor driven at a speed reaches it, and slows before its stop: radians a second each second on a hinge, metres on a slider. A lift that slows faster than things fall throws what stands on it. Zero is at once.")
    float MotorAcceleration = 5.0f;

    SENCHA_FIELD("break_force")
    SENCHA_LABEL("Breaks at force")
    SENCHA_TOOLTIP("Newtons it carries before it breaks. Zero never breaks.")
    float BreakForce = 0.0f;

    SENCHA_FIELD("break_torque")
    SENCHA_LABEL("Breaks at torque")
    SENCHA_TOOLTIP("Newton metres it carries before it breaks. Zero never breaks.")
    float BreakTorque = 0.0f;

    // Set when it breaks. Cleared, the joint is made again.
    SENCHA_FIELD("broken") SENCHA_RUNTIME
    bool Broken = false;
    // Set once `joint.broken` has gone out for this break, so a break made while its zone did not step, or
    // restored from a save, is told once. Cleared with `Broken`.
    SENCHA_FIELD("break_told") SENCHA_RUNTIME
    bool BreakTold = false;

    // Where the joint was placed, in the world, and in each end's space with no scale. Each
    // is taken once, so limits keep meaning what they did however the ends have moved.
    SENCHA_FIELD("placed") SENCHA_RUNTIME
    KeptPose Placed{};
    SENCHA_FIELD("in_a") SENCHA_RUNTIME
    KeptPose InA{};
    SENCHA_FIELD("in_b") SENCHA_RUNTIME
    KeptPose InB{};

    friend bool operator==(const PhysicsJoint&, const PhysicsJoint&) = default;
};

[[nodiscard]] constexpr bool HasMotor(JointKind kind)
{
    return kind == JointKind::Hinge || kind == JointKind::Slider;
}

// Empty is the world; an end that is named is never the world, whether or not it is here.
[[nodiscard]] inline bool IsWorldEnd(const PersistableRef& end)
{
    return !end.Entity.IsValid() && !end.Target.IsValid();
}

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/PhysicsJoint.sencha.h>
#endif
