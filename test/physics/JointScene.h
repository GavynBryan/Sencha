#pragma once

#include "ContactScene.h"

#include <array>
#include <cstdint>
#include <ostream>

// One load held below one holder, by each kind of joint, so a rule that every joint
// keeps is tested once.
namespace JointScene
{
using namespace ContactScene;

// No body is the world.
struct End
{
    PhysicsBodyId Body{};
    BodyTransform Pose{ Vec3d::Zero(), Quatf::Identity() };

    [[nodiscard]] JointEnd Joined() const { return Body.IsValid() ? JointEnd(Body) : JointEnd::World(); }
    [[nodiscard]] Vec3d Direction(const Vec3d& inWorld) const { return Pose.Rotation.Inverse().RotateVector(inWorld); }
    [[nodiscard]] Vec3d Point(const Vec3d& inWorld) const { return Direction(inWorld - Pose.Position); }
    [[nodiscard]] JointFrame Frame(const Vec3d& at, const Vec3d& axis, const Vec3d& normal) const
    {
        return { .Anchor = Point(at), .Axis = Direction(axis), .Normal = Direction(normal) };
    }
};

struct Hang
{
    End Holder{};
    End Load{};
    // Where the load is held, in the world.
    Vec3d At = Vec3d::Zero();
    bool LoadIsA = false;
    JointBreakLimits Break{};
    uint64_t UserData = 0;

    [[nodiscard]] const End& A() const { return LoadIsA ? Load : Holder; }
    [[nodiscard]] const End& B() const { return LoadIsA ? Holder : Load; }
};

struct JointKind
{
    const char* Name;
    bool HoldsTwist;
    PhysicsConstraintId (*Join)(PhysicsWorld&, const Hang&);
};

inline std::ostream& operator<<(std::ostream& out, const JointKind& kind)
{
    return out << kind.Name;
}

// Each is taut at the poses it is made at, and holds what pulls the load down.
inline const std::array kJointKinds = {
    JointKind{ "Fixed", true,
               [](PhysicsWorld& world, const Hang& hang) {
                   const End& a = hang.A();
                   const End& b = hang.B();
                   return world.AddFixedConstraint({
                       .A = a.Joined(),
                       .B = b.Joined(),
                       .BInA = { a.Point(b.Pose.Position), a.Pose.Rotation.Inverse() * b.Pose.Rotation },
                       .Break = hang.Break,
                       .UserData = hang.UserData,
                   });
               } },
    JointKind{ "Ball", false,
               [](PhysicsWorld& world, const Hang& hang) {
                   return world.AddBallConstraint({
                       .A = hang.A().Joined(),
                       .B = hang.B().Joined(),
                       .AnchorInA = hang.A().Point(hang.At),
                       .AnchorInB = hang.B().Point(hang.At),
                       .Break = hang.Break,
                       .UserData = hang.UserData,
                   });
               } },
    JointKind{ "Hinge", true,
               [](PhysicsWorld& world, const Hang& hang) {
                   return world.AddHingeConstraint({
                       .A = hang.A().Joined(),
                       .B = hang.B().Joined(),
                       .FrameInA = hang.A().Frame(hang.At, Vec3d(0.0f, 0.0f, 1.0f), Vec3d::Right()),
                       .FrameInB = hang.B().Frame(hang.At, Vec3d(0.0f, 0.0f, 1.0f), Vec3d::Right()),
                       .Break = hang.Break,
                       .UserData = hang.UserData,
                   });
               } },
    JointKind{ "Distance", false,
               [](PhysicsWorld& world, const Hang& hang) {
                   const Vec3d above = hang.At + Vec3d::Up();
                   return world.AddDistanceConstraint({
                       .A = hang.A().Joined(),
                       .B = hang.B().Joined(),
                       .AnchorInA = hang.A().Point(hang.LoadIsA ? hang.At : above),
                       .AnchorInB = hang.B().Point(hang.LoadIsA ? above : hang.At),
                       .MinDistance = 1.0f,
                       .MaxDistance = 1.0f,
                       .Break = hang.Break,
                       .UserData = hang.UserData,
                   });
               } },
    // Free along X, across what pulls on it.
    JointKind{ "Slider", true,
               [](PhysicsWorld& world, const Hang& hang) {
                   return world.AddSliderConstraint({
                       .A = hang.A().Joined(),
                       .B = hang.B().Joined(),
                       .FrameInA = hang.A().Frame(hang.At, Vec3d::Right(), Vec3d::Up()),
                       .FrameInB = hang.B().Frame(hang.At, Vec3d::Right(), Vec3d::Up()),
                       .Break = hang.Break,
                       .UserData = hang.UserData,
                   });
               } },
    JointKind{ "SwingTwist", true,
               [](PhysicsWorld& world, const Hang& hang) {
                   return world.AddSwingTwistConstraint({
                       .A = hang.A().Joined(),
                       .B = hang.B().Joined(),
                       .FrameInA = hang.A().Frame(hang.At, Vec3d::Up(), Vec3d::Right()),
                       .FrameInB = hang.B().Frame(hang.At, Vec3d::Up(), Vec3d::Right()),
                       .MaxSwing = 0.5f,
                       .MaxSwingAcross = 0.5f,
                       .Break = hang.Break,
                       .UserData = hang.UserData,
                   });
               } },
    JointKind{ "Pulley", false,
               [](PhysicsWorld& world, const Hang& hang) {
                   const Vec3d overLoad = hang.At + Vec3d::Up();
                   const Vec3d holder = hang.At + Vec3d(2.0f, 1.0f, 0.0f);
                   const Vec3d overHolder = holder + Vec3d::Up();
                   return world.AddPulleyConstraint({
                       .A = hang.A().Joined(),
                       .B = hang.B().Joined(),
                       .AnchorInA = hang.A().Point(hang.LoadIsA ? hang.At : holder),
                       .AnchorInB = hang.B().Point(hang.LoadIsA ? holder : hang.At),
                       .WorldPointA = hang.LoadIsA ? overLoad : overHolder,
                       .WorldPointB = hang.LoadIsA ? overHolder : overLoad,
                       .Length = 2.0f,
                       .Break = hang.Break,
                       .UserData = hang.UserData,
                   });
               } },
};

inline constexpr float kLoadHeight = 4.0f;

// A one-kilogram crate held a metre above its centre, by the world unless told otherwise.
struct HungCrate
{
    PhysicsBodyId Crate;
    PhysicsConstraintId Joint;
};

inline HungCrate HangCrate(PhysicsWorld& world, const JointKind& kind, Hang hang = {}, float x = 0.0f)
{
    const Vec3d centre(x, kLoadHeight, 0.0f);
    const PhysicsBodyId crate = world.AddBody(Crate(centre));
    hang.Load = { crate, { centre, Quatf::Identity() } };
    hang.At = centre + Vec3d::Up();
    return { crate, kind.Join(world, hang) };
}
} // namespace JointScene
