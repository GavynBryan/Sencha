#include "authoring/AnatomyFit.h"

#include "authoring/AnatomyFolding.h"
#include "geometry/EvenSurfacePoints.h"

#include <anim/Skeleton.h>
#include <anim/SkinningPalette.h>
#include <assets/skinned_mesh/SkinnedMeshData.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/LongestAxis.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace
{
constexpr float kShortestSegment = 0.005f;
// Points either half of a divided shape is fitted to, at the least.
constexpr std::size_t kLeastHalf = 8;
// Of a part's flesh, the share its shape is widened to cover, but by no more than this.
constexpr float kLeastCovered = 0.85f;
constexpr float kMostWidened = 1.5f;
// A shape that covers less than this follows its flesh poorly, where two would cover this much more of it.
constexpr float kFollowsWell = 0.9f;
constexpr float kWorthTwo = 0.06f;
constexpr std::size_t kFleshPoints = 8000;

float Percentile(std::vector<float> values, float share)
{
    const auto at = static_cast<std::ptrdiff_t>(share * static_cast<float>(values.size() - 1) + 0.5f);
    std::nth_element(values.begin(), values.begin() + at, values.end());
    return values[static_cast<std::size_t>(at)];
}

// A capsule along the longest way through the points and about as wide as them, or a sphere where that leaves it no
// length. In the space of `bone`.
CollisionShape ShapeAround(const BoundFlesh& flesh, const FleshPoints& part, const Transform3f& bone)
{
    std::vector<Vec3d> points;
    Vec3d mean = Vec3d::Zero();
    for (const std::uint32_t point : part)
    {
        points.push_back(flesh.Positions[point]);
        mean += flesh.Positions[point] * (1.0f / static_cast<float>(part.size()));
    }
    Vec3d axis = LongestAxisOf(points);
    if (axis.Dot(mean - bone.Position) < 0.0f)
        axis = -axis;

    std::vector<float> along;
    std::vector<float> across;
    for (const Vec3d& point : points)
    {
        along.push_back((point - mean).Dot(axis));
        across.push_back((point - mean - axis * along.back()).Magnitude());
    }
    CollisionShape shape;
    shape.Radius = std::max(Percentile(across, 0.75f), 0.005f);
    const float from = std::min(Percentile(along, 0.02f) + shape.Radius, 0.0f);
    const float to = std::max(Percentile(along, 0.98f) - shape.Radius, 0.0f);
    shape.HalfHeight = (to - from) * 0.5f;
    shape.Type = shape.HalfHeight < kShortestSegment ? CollisionShapeType::Sphere : CollisionShapeType::Capsule;
    shape.Center = bone.InverseTransformPoint(mean + axis * ((from + to) * 0.5f));
    if (shape.Type == CollisionShapeType::Sphere)
        shape.HalfHeight = 0.0f;
    else
        shape.Orientation = bone.Rotation.Conjugate() * ShortestTurnFromUp(axis);
    return shape;
}

float ShareCovered(const BoundFlesh& flesh, const FleshPoints& part, std::span<const CollisionShape> shapes,
                   const Transform3f& bone)
{
    const auto covered = std::ranges::count_if(part, [&](std::uint32_t point) {
        const Vec3d inBone = bone.InverseTransformPoint(flesh.Positions[point]);
        return std::ranges::any_of(shapes, [&](const CollisionShape& shape) {
            return CollisionShapeDistance(shape, inBone) <= kFitSlack;
        });
    });
    return static_cast<float>(covered) / static_cast<float>(part.size());
}

struct FittedShape
{
    CollisionShape Shape;
    float Covered = 0.0f;
};

FittedShape FitShape(const BoundFlesh& flesh, const FleshPoints& part, const Transform3f& bone)
{
    constexpr float kStep = 1.03f;
    FittedShape fitted{ .Shape = ShapeAround(flesh, part, bone) };
    const float widest = fitted.Shape.Radius * kMostWidened;
    fitted.Covered = ShareCovered(flesh, part, std::span(&fitted.Shape, 1), bone);
    while (fitted.Covered < kLeastCovered && fitted.Shape.Radius * kStep < widest)
    {
        fitted.Shape.Radius *= kStep;
        fitted.Covered = ShareCovered(flesh, part, std::span(&fitted.Shape, 1), bone);
    }
    return fitted;
}

bool FollowsBetterInTwo(const BoundFlesh& flesh, const FleshPoints& part, float covered, const Transform3f& bone)
{
    if (covered >= kFollowsWell)
        return false;
    const std::optional<std::array<CollisionShape, 2>> halves = FitInTwo(flesh, part, bone);
    return halves && ShareCovered(flesh, part, *halves, bone) >= covered + kWorthTwo;
}

// Up the skeleton from a part's bone, through the bones folded into others.
void HangBySkeleton(AnatomyFit& fit, const SkeletonData& skeleton, const std::vector<std::size_t>& into)
{
    for (AnatomyGuess& guess : fit.Parts)
        for (std::int32_t up = skeleton.Joints[guess.Bone].ParentIndex; up >= 0;
             up = skeleton.Joints[static_cast<std::size_t>(up)].ParentIndex)
        {
            const auto bone = static_cast<std::uint16_t>(into[static_cast<std::size_t>(up)]);
            if (const std::optional<std::size_t> part = fit.PartOn(bone); part && bone != guess.Bone)
            {
                guess.HangsFrom = static_cast<std::int16_t>(*part);
                break;
            }
        }
}

std::size_t TopOf(const AnatomyFit& fit, std::size_t part)
{
    for (std::size_t steps = 0; steps < fit.Parts.size() && fit.Parts[part].HangsFrom != kHangsFromNothing; ++steps)
        part = static_cast<std::size_t>(fit.Parts[part].HangsFrom);
    return part;
}

struct Touch
{
    std::size_t Part = 0;
    std::size_t Onto = 0;
    float Gap = std::numeric_limits<float>::max();
};

// Of the parts that hang from nothing, the one whose flesh is nearest to a part that hangs from the root.
std::optional<Touch> NearestToTheBody(const AnatomyFit& fit, const BoundFlesh& flesh, std::size_t root)
{
    std::vector<std::size_t> loose;
    std::vector<std::size_t> body;
    for (std::size_t part = 0; part < fit.Parts.size(); ++part)
        if (TopOf(fit, part) == root)
            body.push_back(part);
        else if (fit.Parts[part].HangsFrom == kHangsFromNothing)
            loose.push_back(part);
    Touch nearest;
    for (const std::size_t part : loose)
        for (const std::size_t onto : body)
            if (const float gap = FleshGap(flesh, fit.Parts[part].Points, fit.Parts[onto].Points); gap < nearest.Gap)
                nearest = { .Part = part, .Onto = onto, .Gap = gap };
    return loose.empty() ? std::nullopt : std::optional(nearest);
}

// Everything that hangs from nothing but the part most others hang from is joined to it, the nearest first.
void HangByTouch(AnatomyFit& fit, const BoundFlesh& flesh)
{
    std::vector<std::size_t> held(fit.Parts.size(), 0);
    for (std::size_t part = 0; part < fit.Parts.size(); ++part)
        ++held[TopOf(fit, part)];
    const auto root = static_cast<std::size_t>(std::ranges::max_element(held) - held.begin());
    while (const std::optional<Touch> touch = NearestToTheBody(fit, flesh, root))
    {
        fit.Parts[touch->Part].HangsFrom = static_cast<std::int16_t>(touch->Onto);
        fit.Parts[touch->Part].AgainstSkeleton = true;
    }
}
} // namespace

float BoundFlesh::Size() const
{
    Aabb3d box = Aabb3d::Empty();
    for (const Vec3d& position : Positions)
        box.ExpandToInclude(position);
    const Vec3d half = Positions.empty() ? Vec3d::Zero() : box.HalfExtent();
    return 2.0f * std::max({ half.X, half.Y, half.Z });
}

BoundFlesh FleshOf(const SkinnedMeshData& mesh)
{
    BoundFlesh flesh;
    for (const SurfacePoint& point : EvenSurfacePoints(mesh.Geometry, kFleshPoints))
    {
        if (point.Vertex >= mesh.Skinning.Influences.size())
            continue;
        const MeshSkinInfluence& influence = mesh.Skinning.Influences[point.Vertex];
        const std::ptrdiff_t most = std::ranges::max_element(influence.Weights) - std::begin(influence.Weights);
        flesh.Positions.push_back(point.Position);
        flesh.Joints.push_back(influence.Joints[most]);
    }
    return flesh;
}

std::vector<Transform3f> BoundJoints(const SkeletonData& skeleton)
{
    std::vector<Mat4> model;
    BuildBindModelTransforms(skeleton, model);
    std::vector<Transform3f> joints;
    for (const Mat4& joint : model)
    {
        const Transform3f bound = Transform3f::FromMat4(joint);
        joints.emplace_back(bound.Position, bound.Rotation, Vec3d::One());
    }
    return joints;
}

std::optional<std::size_t> AnatomyFit::PartOn(std::uint16_t bone) const
{
    const auto found = std::ranges::find(Parts, bone, &AnatomyGuess::Bone);
    return found != Parts.end() ? std::optional(static_cast<std::size_t>(found - Parts.begin())) : std::nullopt;
}

AnatomyFit FitAnatomy(const BoundFlesh& flesh, const SkeletonData& skeleton, const AnatomyFitSettings& settings)
{
    AnatomyFit fit;
    if (flesh.Positions.empty() || skeleton.Joints.empty())
        return fit;
    const std::vector<Transform3f> bound = BoundJoints(skeleton);
    PartFlesh bones = FoldIntoParts(flesh, skeleton, bound, settings);
    for (std::size_t bone = 0; bone < bones.Of.size(); ++bone)
    {
        if (bones.Of[bone].empty())
            continue;
        const FittedShape fitted = FitShape(flesh, bones.Of[bone], bound[bone]);
        fit.Parts.push_back({ .Bone = static_cast<std::uint16_t>(bone), .Shape = fitted.Shape,
                              .Covered = fitted.Covered,
                              .BetterInTwo = FollowsBetterInTwo(flesh, bones.Of[bone], fitted.Covered, bound[bone]),
                              .Points = std::move(bones.Of[bone]) });
    }
    HangBySkeleton(fit, skeleton, bones.Into);
    HangByTouch(fit, flesh);
    return fit;
}

std::optional<std::array<CollisionShape, 2>> FitInTwo(const BoundFlesh& flesh, const std::vector<std::uint32_t>& points,
                                                      const Transform3f& bone)
{
    if (points.empty())
        return std::nullopt;
    std::vector<Vec3d> at;
    Vec3d mean = Vec3d::Zero();
    for (const std::uint32_t point : points)
    {
        at.push_back(flesh.Positions[point]);
        mean += flesh.Positions[point] * (1.0f / static_cast<float>(points.size()));
    }
    const Vec3d axis = LongestAxisOf(at);
    std::array<FleshPoints, 2> halves;
    for (const std::uint32_t point : points)
        halves[(flesh.Positions[point] - mean).Dot(axis) < 0.0f ? 0 : 1].push_back(point);
    if (halves[0].size() < kLeastHalf || halves[1].size() < kLeastHalf)
        return std::nullopt;
    return std::array{ FitShape(flesh, halves[0], bone).Shape, FitShape(flesh, halves[1], bone).Shape };
}
