#include "authoring/AnatomyPlacement.h"

#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyReading.h"

#include <anatomy/PosedAnatomyShapes.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/SwingTwist.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

namespace
{
constexpr float kTouching = 0.001f;
constexpr int kMostSteps = 64;
// How near a ray must pass to the flesh to be pointing at it, as a share of the character.
constexpr float kFleshReach = 0.02f;

// How far along a ray, in the shape's own space, it meets it. No step is longer than the shape is away.
std::optional<float> DistanceToShape(const CollisionShape& shape, const Ray3d& ray)
{
    const float furthest = (shape.Center - ray.Origin).Magnitude() + CollisionShapeBoundingRadius(shape);
    float along = 0.0f;
    for (int step = 0; step < kMostSteps && along <= furthest; ++step)
    {
        const float away = CollisionShapeDistance(shape, ray.Origin + ray.Direction * along);
        if (away < kTouching)
            return along;
        along += away;
    }
    return std::nullopt;
}

std::optional<float> DistanceToShape(const CollisionShape& shape, const Transform3f& frame, const Ray3d& ray)
{
    return DistanceToShape(shape, Ray3d(frame.InverseTransformPoint(ray.Origin),
                                        frame.Rotation.Conjugate().RotateVector(ray.Direction)));
}

struct NearestHit
{
    std::optional<AnatomyHit> Hit;
    float Along = std::numeric_limits<float>::max();

    void Offer(AnatomyHit hit, const CollisionShape& shape, const Transform3f& frame, const Ray3d& ray)
    {
        if (const std::optional<float> along = DistanceToShape(shape, frame, ray); along && *along < Along)
        {
            Along = *along;
            Hit = hit;
        }
    }
};

void MeasureLimb(const CollisionShape& shape, const Vec3d& along, PlacedJoint& placed)
{
    placed.Reach = CollisionShapeReach(shape, along);
    const auto [one, other] = OrthonormalBasisOf(along);
    for (const Vec3d& side : { one, other })
        placed.Girth = std::max(placed.Girth, CollisionShapeReach(shape, side) - shape.Center.Dot(side));
}

std::optional<AnatomyHit> FleshNear(const PosedCharacter& posed, const Ray3d& ray)
{
    const AnatomyCharacter& character = posed.Character;
    std::vector<Transform3f> frames;
    for (std::uint16_t bone = 0; bone < character.Bound.size(); ++bone)
        frames.push_back(posed.BoneFrame(bone));
    const float reach = character.Flesh.Size() * kFleshReach;
    std::optional<AnatomyHit> hit;
    float nearest = std::numeric_limits<float>::max();
    for (std::size_t point = 0; point < character.Flesh.Positions.size(); ++point)
    {
        const std::uint16_t bone = character.Flesh.Joints[point];
        if (bone >= frames.size())
            continue;
        const Vec3d inBone = character.Bound[bone].InverseTransformPoint(character.Flesh.Positions[point]);
        const Vec3d offset = frames[bone].TransformPoint(inBone) - ray.Origin;
        const float along = offset.Dot(ray.Direction);
        if (along > 0.0f && along < nearest && (offset - ray.Direction * along).Magnitude() < reach)
        {
            nearest = along;
            hit = AnatomyHit{ .What = AnatomyHit::Kind::Flesh, .Index = bone };
        }
    }
    return hit;
}

void OfferParts(const PosedCharacter& posed, const AnatomyReading& reading, const Ray3d& ray,
                std::optional<std::size_t> butNot, NearestHit& nearest)
{
    for (std::size_t part = 0; part < reading.Body.Parts.size(); ++part)
        if (reading.Bones[part] && part != butNot)
            for (const AnatomyShape& shape : reading.Body.Parts[part].Shapes)
                nearest.Offer({ .What = AnatomyHit::Kind::Part, .Index = part }, shape.Shape,
                              posed.BoneFrame(*reading.Bones[part]), ray);
}
} // namespace

Transform3f PosedCharacter::BoneFrame(std::uint16_t bone) const
{
    return JointInMetres(Model[bone], Character.UnitsPerMetre[bone]);
}

std::optional<PlacedJoint> PlaceJoint(const PosedCharacter& posed, const AnatomyReading& reading, std::size_t part)
{
    const AnatomyPart& at = reading.Body.Parts[part];
    const std::int16_t held = at.HangsFrom;
    if (held == kHangsFromNothing || !reading.Bones[part] || !reading.Bones[static_cast<std::size_t>(held)])
        return std::nullopt;
    const std::uint16_t bone = *reading.Bones[part];
    const std::uint16_t above = *reading.Bones[static_cast<std::size_t>(held)];
    const std::vector<Transform3f>& bound = posed.Character.Bound;
    const Transform3f now = posed.BoneFrame(bone);
    const Quatf holding = posed.BoneFrame(above).Rotation;

    PlacedJoint placed;
    placed.Centre = now.Position;
    placed.Rest = holding * bound[above].Rotation.Conjugate() * bound[bone].Rotation;
    const Vec3d along = LiesAlong(at);
    const bool cone = at.Joint.Kind == AnatomyJointKind::Cone;
    const Vec3d zero = cone ? at.Joint.Toward
                            : UnitOr(along - at.Joint.Axis * along.Dot(at.Joint.Axis), PlainTowardOf(at.Joint.Axis));
    placed.Axis = placed.Rest.RotateVector(at.Joint.Axis);
    placed.Zero = placed.Rest.RotateVector(zero);
    const Quatf turn = TurnFromBound(now.Rotation, holding, bound[bone].Rotation, bound[above].Rotation);
    placed.Turn = TwistAbout(turn, at.Joint.Axis);
    placed.Lies = now.Rotation.RotateVector(cone ? at.Joint.Axis : zero);
    placed.Scale = now.Scale;
    if (!at.Shapes.empty())
        MeasureLimb(ScaledCollisionShape(at.Shapes.front().Shape, now.Scale), along, placed);
    return placed;
}

std::vector<std::size_t> ShapesUnder(const PosedCharacter& posed, const AnatomyReading& reading, const Ray3d& ray,
                                     std::size_t part)
{
    if (!reading.Bones[part])
        return {};
    const std::vector<AnatomyShape>& shapes = reading.Body.Parts[part].Shapes;
    const Transform3f frame = posed.BoneFrame(*reading.Bones[part]);
    std::vector<std::pair<float, std::size_t>> met;
    for (std::size_t shape = 0; shape < shapes.size(); ++shape)
        if (const std::optional<float> along = DistanceToShape(shapes[shape].Shape, frame, ray))
            met.emplace_back(*along, shape);
    std::ranges::sort(met);
    std::vector<std::size_t> under;
    for (const auto& [along, shape] : met)
        under.push_back(shape);
    return under;
}

std::optional<std::size_t> OtherPartUnder(const PosedCharacter& posed, const AnatomyReading& reading,
                                          const Ray3d& ray, std::size_t butNot)
{
    NearestHit nearest;
    OfferParts(posed, reading, ray, butNot, nearest);
    return nearest.Hit ? std::optional(nearest.Hit->Index) : std::nullopt;
}

std::optional<AnatomyHit> HitOnBody(const PosedCharacter& posed, const AnatomyReading& reading, const Ray3d& ray)
{
    NearestHit nearest;
    OfferParts(posed, reading, ray, std::nullopt, nearest);
    for (const std::size_t ghost : reading.Ghosts)
        nearest.Offer({ .What = AnatomyHit::Kind::Guess, .Index = ghost }, reading.Guess.Parts[ghost].Shape,
                      posed.BoneFrame(reading.Guess.Parts[ghost].Bone), ray);
    return nearest.Hit ? nearest.Hit : FleshNear(posed, ray);
}
