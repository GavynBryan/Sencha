#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/SwingTwist.h>

#include <cstdint>

enum class JointRangeKind : std::uint8_t
{
    Stiff,
    Hinge,
    Cone,
};

// How a bone may turn against what holds it. Zero is how it rests there.
struct JointRange
{
    JointRangeKind Kind = JointRangeKind::Stiff;
    Vec3d Axis = Vec3d::Up(); // unit, in the bone: a hinge's pin, or the middle of a cone
    float MinTurn = 0.0f;     // radians about the axis
    float MaxTurn = 0.0f;
    float Swing = 0.0f;       // radians a cone's axis may lean from the middle toward `Toward`, or away from it
    float SwingAcross = 0.0f; // and square to that
    Vec3d Toward = Vec3d::Right(); // unit, in the bone and square to the axis

    bool operator==(const JointRange&) const = default;
};

// What `Toward` is of a cone about this axis that does not say.
[[nodiscard]] Vec3d PlainTowardOf(const Vec3d& axis);
[[nodiscard]] SwingLimit SwingLimitOf(const JointRange& cone);

// The bone's turn from how it rests against its holder, in the bone. All four are in one space, and the bound two are
// of any moment in which it rests.
[[nodiscard]] Quatf TurnFromBound(const Quatf& bone, const Quatf& held, const Quatf& boundBone, const Quatf& boundHeld);
// The nearest turn the range has: the twist held between its ends, and the lean on its own side of the cone.
[[nodiscard]] Quatf WithinRange(const JointRange& range, const Quatf& turn);
