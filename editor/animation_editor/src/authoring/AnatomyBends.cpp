#include "authoring/AnatomyBends.h"

#include "authoring/AnatomyAngles.h"
#include "authoring/AnatomyFit.h"

#include <anim/AnimationClip.h>
#include <anim/AnimationClipSampling.h>
#include <anim/Skeleton.h>
#include <math/geometry/3d/LongestAxis.h>
#include <math/geometry/3d/SwingTwist.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr float kSecondsApart = 1.0f / 15.0f;
// Of one clip, so a long one costs no more than this.
constexpr int kMostMoments = 60;

constexpr float kStillTurn = ToRadians(5.0f);
// A hinge's own axis leans no more than this in any clip, nor more than a share of how far it turns.
constexpr float kHingeLean = ToRadians(20.0f);
constexpr float kHingeLeanShare = 0.4f;
// Less than this past a limit is not worth saying.
constexpr float kWorthSaying = ToRadians(1.0f);
constexpr float kLeastHinge = ToRadians(1.0f);
constexpr float kRestingSwing = ToRadians(30.0f);
constexpr float kRestingTwist = ToRadians(20.0f);

void AppendTurns(std::span<const Mat4> model, std::vector<Quatf>& turns)
{
    for (const Mat4& joint : model)
        turns.push_back(Transform3f::FromMat4(joint).Rotation);
}

// A turn as its axis times its angle, the short way round.
Vec3d AxisAngle(const Quatf& turn)
{
    const Quatf near = turn.W < 0.0f ? -turn : turn;
    const Vec3d axis(near.X, near.Y, near.Z);
    const float sine = axis.Magnitude();
    return sine > 1.0e-6f ? axis * (2.0f * std::atan2(sine, near.W) / sine) : Vec3d::Zero();
}

// The way most turning is about, turned so most of it is positive.
Vec3d MainPin(std::span<const Vec3d> turned)
{
    std::vector<Vec3d> bothWays(turned.begin(), turned.end());
    for (const Vec3d& turn : turned)
        bothWays.push_back(-turn);
    const Vec3d pin = LongestAxisOf(bothWays);
    float least = 0.0f;
    float most = 0.0f;
    for (const Vec3d& turn : turned)
    {
        least = std::min(least, turn.Dot(pin));
        most = std::max(most, turn.Dot(pin));
    }
    return most >= -least ? pin : -pin;
}
} // namespace

PosedMoments MomentsOf(const SkeletonData& skeleton, std::span<const NamedClip> clips)
{
    PosedMoments moments;
    for (const Transform3f& joint : BoundJoints(skeleton))
        moments.Bound.push_back(joint.Rotation);
    std::vector<Transform3f> pose;
    std::vector<Mat4> model;
    for (const auto& [name, path, clip] : clips)
    {
        if (clip == nullptr)
            continue;
        const float duration = clip->DurationSeconds;
        const int steps = std::clamp(static_cast<int>(std::ceil(duration / kSecondsApart)), 1, kMostMoments);
        for (int step = 0; step <= steps; ++step)
        {
            const float seconds = duration * static_cast<float>(step) / static_cast<float>(steps);
            SampleAnimationClip(*clip, skeleton, seconds, pose);
            BuildPosedModelTransforms(skeleton, pose, model);
            AppendTurns(model, moments.Turns);
            moments.When.push_back({ .Clip = name, .Path = path, .Seconds = seconds });
        }
    }
    return moments;
}

Quatf TurnFromBound(const Quatf& bone, const Quatf& held, const Quatf& boundBone, const Quatf& boundHeld)
{
    const Quatf resting = boundHeld.Conjugate() * boundBone;
    return (resting.Conjugate() * (held.Conjugate() * bone)).Normalized();
}

std::vector<Quatf> TurnsAgainst(const PosedMoments& moments, std::uint16_t bone, std::uint16_t held)
{
    std::vector<Quatf> turns;
    const std::size_t joints = moments.Bound.size();
    if (bone >= joints || held >= joints)
        return turns;
    for (std::size_t moment = 0; moment < moments.Turns.size(); moment += joints)
        turns.push_back(TurnFromBound(moments.Turns[moment + bone], moments.Turns[moment + held], moments.Bound[bone],
                                      moments.Bound[held]));
    return turns;
}

UsedBend BendAbout(const Vec3d& axis, const Vec3d& toward, std::span<const Quatf> turns)
{
    UsedBend used;
    std::vector<AxisLean> leans;
    for (std::size_t at = 0; at < turns.size(); ++at)
    {
        const float twist = TwistAbout(turns[at], axis);
        leans.push_back(LeanOf(turns[at], axis, toward));
        if (twist < used.Least)
        {
            used.Least = twist;
            used.LeastAt = at;
        }
        if (twist > used.Most)
        {
            used.Most = twist;
            used.MostAt = at;
        }
    }
    used.Leans = OutermostOf(leans);
    return used;
}

std::vector<UsedBend> BendsUsed(const AnatomyData& body, std::span<const std::optional<std::uint16_t>> bones,
                                const PosedMoments& moments)
{
    std::vector<UsedBend> used(body.Parts.size());
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
        if (const std::int16_t held = body.Parts[part].HangsFrom;
            held != kHangsFromNothing && bones[part] && bones[static_cast<std::size_t>(held)])
            used[part] = BendAbout(body.Parts[part].Joint.Axis, body.Parts[part].Joint.Toward,
                                   TurnsAgainst(moments, *bones[part], *bones[static_cast<std::size_t>(held)]));
    return used;
}

PastLimit PastLimits::Furthest() const
{
    return std::ranges::max({ Back, On, Lean }, {}, &PastLimit::By);
}

PastLimits PastLimitsOf(const AnatomyJoint& joint, const UsedBend& used)
{
    const auto past = [](float by, std::size_t at) {
        return by > kWorthSaying ? PastLimit{ .By = by, .At = at } : PastLimit{};
    };
    if (joint.Kind == AnatomyJointKind::Stiff)
        return {};
    PastLimits limits{ .Back = past(joint.MinTurn - used.Least, used.LeastAt),
                       .On = past(used.Most - joint.MaxTurn, used.MostAt),
                       .Lean = {} };
    if (joint.Kind == AnatomyJointKind::Cone)
        for (const UsedLean& leant : used.Leans)
            if (const PastLimit lean = past(PastSwing(SwingLimitOf(joint), leant.Lean), leant.At); lean.By > limits.Lean.By)
                limits.Lean = lean;
    return limits;
}

void SetJointLimit(AnatomyJoint& joint, float AnatomyJoint::* limit, float radians)
{
    joint.*limit = radians;
    if (joint.Kind != AnatomyJointKind::Hinge || joint.MaxTurn - joint.MinTurn >= kLeastHinge)
        return;
    if (limit == &AnatomyJoint::MinTurn)
        joint.MinTurn = joint.MaxTurn - kLeastHinge;
    else
        joint.MaxTurn = joint.MinTurn + kLeastHinge;
}

AnatomyJoint WidenedTo(AnatomyJoint joint, const UsedBend& used)
{
    if (joint.Kind == AnatomyJointKind::Stiff)
        return joint;
    if (used.Least < joint.MinTurn)
        joint.MinTurn = -UpToAWholeDegree(-used.Least);
    if (used.Most > joint.MaxTurn)
        joint.MaxTurn = UpToAWholeDegree(used.Most);
    if (joint.Kind == AnatomyJointKind::Cone)
    {
        const SwingLimit widened = WidenedTo(SwingLimitOf(joint), used.Leans);
        joint.Swing = widened.Toward;
        joint.SwingAcross = widened.Across;
    }
    return joint;
}

AnatomyJoint RoundCone(const Vec3d& axis, float minTurn, float maxTurn, float swing)
{
    return { .Kind = AnatomyJointKind::Cone, .Axis = axis, .MinTurn = minTurn, .MaxTurn = maxTurn, .Swing = swing,
             .SwingAcross = swing, .Toward = PlainTowardOf(axis) };
}

AnatomyJoint GuessedJoint(const Vec3d& along, std::span<const Quatf> turns)
{
    std::vector<Vec3d> turned;
    float furthest = 0.0f;
    for (const Quatf& turn : turns)
    {
        turned.push_back(AxisAngle(turn));
        furthest = std::max(furthest, turned.back().Magnitude());
    }
    if (furthest < kStillTurn)
        return RoundCone(along, -kRestingTwist, kRestingTwist, kRestingSwing);
    const Vec3d pin = MainPin(turned);
    if (const UsedBend bent = BendAbout(pin, PlainTowardOf(pin), turns);
        FurthestLeanOf(bent.Leans) <= std::min(kHingeLean, (bent.Most - bent.Least) * kHingeLeanShare))
        return { .Kind = AnatomyJointKind::Hinge, .Axis = pin, .MinTurn = -WithRoom(-bent.Least),
                 .MaxTurn = WithRoom(bent.Most) };
    const UsedBend leaned = BendAbout(along, PlainTowardOf(along), turns);
    AnatomyJoint cone = RoundCone(along, -WithRoom(-leaned.Least), WithRoom(leaned.Most), 0.0f);
    FitCone(cone, leaned.Leans);
    return cone;
}

Vec3d LiesAlong(const CollisionShape& shape)
{
    const Vec3d end = shape.Center
                    + (shape.Type == CollisionShapeType::Capsule
                           ? shape.Orientation.RotateVector(Vec3d::Up()) * (shape.HalfHeight + shape.Radius)
                           : Vec3d::Zero());
    return UnitOr(end, Vec3d::Up());
}

Vec3d LiesAlong(const AnatomyPart& part)
{
    return part.Shapes.empty() ? Vec3d::Up() : LiesAlong(part.Shapes.front().Shape);
}

void GuessJoints(AnatomyFit& fit, const PosedMoments& moments)
{
    for (AnatomyGuess& guess : fit.Parts)
        guess.Joint = guess.HangsFrom == kHangsFromNothing
                        ? AnatomyJoint{}
                        : GuessedJoint(LiesAlong(guess.Shape),
                                       TurnsAgainst(moments, guess.Bone,
                                                    fit.Parts[static_cast<std::size_t>(guess.HangsFrom)].Bone));
}
