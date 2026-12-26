#include "authoring/AnatomyMirror.h"

#include <anim/Skeleton.h>
#include <math/geometry/3d/Aabb3d.h>

#include <algorithm>

namespace
{
// Shares of the skeleton's size: how near the middle a bone is in it, and how far from its mirror image one may stand.
constexpr float kMiddle = 0.01f;
constexpr float kReach = 0.03f;

Vec3d Across(const Vec3d& vector)
{
    return { -vector.X, vector.Y, vector.Z };
}

float SizeOf(std::span<const Transform3f> bound)
{
    Aabb3d box = Aabb3d::Empty();
    for (const Transform3f& joint : bound)
        box.ExpandToInclude(joint.Position);
    return bound.empty() ? 0.0f : 2.0f * box.HalfExtent().Magnitude();
}

Vec3d ParentPosition(const SkeletonData& skeleton, std::span<const Transform3f> bound, std::size_t joint)
{
    const std::int32_t parent = skeleton.Joints[joint].ParentIndex;
    return bound[parent >= 0 ? static_cast<std::size_t>(parent) : joint].Position;
}
} // namespace

bool IsOnTheLeft(const Vec3d& position)
{
    return position.X < 0.0f;
}

std::optional<std::uint16_t> OppositeJoint(const SkeletonData& skeleton, std::span<const Transform3f> bound,
                                           std::uint16_t joint)
{
    const float size = SizeOf(bound);
    if (joint >= bound.size() || std::abs(bound[joint].Position.X) <= kMiddle * size)
        return std::nullopt;
    const Vec3d wanted = Across(bound[joint].Position);
    // Two bones may stand in one place, and what they come from tells them apart.
    const Vec3d wantedParent = Across(ParentPosition(skeleton, bound, joint));
    std::optional<std::uint16_t> best;
    float nearest = 0.0f;
    for (std::size_t other = 0; other < bound.size(); ++other)
    {
        const float away = (bound[other].Position - wanted).Magnitude();
        if (other == joint || away > kReach * size)
            continue;
        const float apart = away + (ParentPosition(skeleton, bound, other) - wantedParent).Magnitude();
        if (!best || apart < nearest)
        {
            best = static_cast<std::uint16_t>(other);
            nearest = apart;
        }
    }
    return best;
}

CollisionShape MirroredShape(const CollisionShape& shape, const Transform3f& from, const Transform3f& to)
{
    CollisionShape mirrored = shape;
    mirrored.Center = to.InverseTransformPoint(Across(from.TransformPoint(shape.Center)));
    const Quatf turn = from.Rotation * shape.Orientation;
    mirrored.Orientation = to.Rotation.Conjugate() * Quatf{ turn.X, -turn.Y, -turn.Z, turn.W };
    return mirrored;
}

Vec3d MirroredDirection(const Vec3d& direction, const Transform3f& from, const Transform3f& to)
{
    return to.Rotation.Conjugate().RotateVector(Across(from.Rotation.RotateVector(direction)));
}

AnatomyJoint MirroredJoint(const AnatomyJoint& joint, const Transform3f& from, const Transform3f& to)
{
    AnatomyJoint mirrored = joint;
    const Vec3d axis = MirroredDirection(joint.Axis, from, to);
    // A hinge's pin is what turns, and the middle of a cone is where something points: a mirror turns the one end for
    // end and not the other, which turns the other way about it instead.
    const bool points = joint.Kind == AnatomyJointKind::Cone;
    mirrored.Toward = MirroredDirection(joint.Toward, from, to);
    mirrored.Axis = points ? axis : -axis;
    if (points)
    {
        mirrored.MinTurn = -joint.MaxTurn;
        mirrored.MaxTurn = -joint.MinTurn;
    }
    return mirrored;
}
