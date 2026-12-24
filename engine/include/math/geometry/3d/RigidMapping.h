#pragma once

#include <math/geometry/3d/Transform3d.h>

#include <cassert>
#include <cmath>

// How far from one each scale axis may be for the mapping to count as rigid.
inline constexpr float kRigidScaleTolerance = 1.0e-4f;
// How far below one the cosine between up and mapped up may fall for the mapping
// to count as keeping up (about a quarter of a degree).
inline constexpr float kUprightCosineTolerance = 1.0e-5f;

[[nodiscard]] inline bool IsRigidMapping(const Transform3f& mapping)
{
    return std::abs(mapping.Scale.X - 1.0f) <= kRigidScaleTolerance
        && std::abs(mapping.Scale.Y - 1.0f) <= kRigidScaleTolerance
        && std::abs(mapping.Scale.Z - 1.0f) <= kRigidScaleTolerance;
}

[[nodiscard]] inline Transform3f InverseRigidMapping(const Transform3f& mapping)
{
    assert(IsRigidMapping(mapping) && "a scaled transform has no rigid inverse");
    const Quatf back = mapping.Rotation.Conjugate();
    return Transform3f{ back.RotateVector(-mapping.Position), back, Vec3d::One() };
}

[[nodiscard]] inline bool SameUp(const Vec3d& a, const Vec3d& b) { return 1.0f - a.Dot(b) <= kUprightCosineTolerance; }

[[nodiscard]] inline bool KeepsUp(const Quatf& rotation, const Vec3d& up)
{
    return SameUp(rotation.RotateVector(up), up);
}

// Whether a body that stood along `up` and turned by `bodyTurn` stands otherwise than `mapping` carried it. Not so for
// one carried whole, or one whose up the mapping keeps or took along.
[[nodiscard]] inline bool KeptStanding(const Quatf& mapping, const Quatf& bodyTurn, const Vec3d& up)
{
    return !SameUp(mapping.RotateVector(up), bodyTurn.RotateVector(up));
}

// For a turn of the world itself. Whether it keeps a character standing is KeepsUp, asked with that character's up.
[[nodiscard]] inline bool KeepsWorldUp(const Quatf& rotation) { return KeepsUp(rotation, Vec3d::Up()); }

// For a turn measured in a body's own axes or in its gravity frame, where up is +Y whichever way the body stands.
[[nodiscard]] inline bool KeepsOwnUp(const Quatf& rotation) { return KeepsUp(rotation, Vec3d::Up()); }

// Radians about +Y: 0 facing -Z, positive turning towards -X, as FromAxisAngle(Up, yaw) turns.
[[nodiscard]] inline float YawOfDirection(const Vec3d& direction) { return std::atan2(-direction.X, -direction.Z); }

// Of forward turned by `rotation`, about +Y of the space the rotation is in.
[[nodiscard]] inline float YawOfRotation(const Quatf& rotation)
{
    return YawOfDirection(rotation.RotateVector(Vec3d::Forward()));
}

// Takes `centre` where `mapping` takes it and turns by `turn` in place of the mapping's own rotation.
[[nodiscard]] inline Transform3f MappingTurnedBy(const Transform3f& mapping, const Vec3d& centre, const Quatf& turn)
{
    return Transform3f{ mapping.TransformPoint(centre) - turn.RotateVector(centre), turn, Vec3d::One() };
}

// Takes `centre` where `mapping` takes it and turns only about `up`, a unit vector, by `yaw`, so what stood along
// `up` still does. A mapping that keeps `up` is returned as it is.
[[nodiscard]] inline Transform3f PoseMappingAbout(const Transform3f& mapping, const Vec3d& centre, float yaw,
                                                  const Vec3d& up)
{
    if (KeepsUp(mapping.Rotation, up))
        return mapping;
    return MappingTurnedBy(mapping, centre, Quatf::FromAxisAngle(up, yaw));
}
