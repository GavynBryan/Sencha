#include <anim/LimbSolver.h>

#include <math/geometry/3d/ShortestTurn.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace
{
constexpr float kHalfTurn = std::numbers::pi_v<float>;
constexpr float kEndless = std::numeric_limits<float>::infinity();
// Of the limb's length. What is left after this many goes is what the ranges do not allow.
constexpr float kNearEnough = 1.0e-4f;
constexpr int kMostReachRounds = 4;
constexpr float kFacesNearEnough = 1.0e-3f; // radians
constexpr int kMostFacingRounds = 4;

// The lower bone as something that turns about one pin, with the upper bone where the clip has it.
struct Elbow
{
    Vec3d Pin;
    Quatf Zero; // the bone at no turn
    Vec3d Arm;  // from the elbow to the end, at no turn
    float Least = 0.0f;
    float Most = 0.0f;
    float Clip = 0.0f; // how far the clip has it turned

    [[nodiscard]] Quatf At(float turn) const { return Quatf::FromAxisAngle(Pin, turn) * Zero; }
};

Elbow HingedElbow(const LimbBone& lower, const Vec3d& arm)
{
    const Quatf zero = lower.Held * lower.Rest;
    return { .Pin = zero.RotateVector(lower.Range.Axis), .Zero = zero,
             .Arm = zero.RotateVector(lower.Turned.Conjugate().RotateVector(arm)),
             .Least = lower.Range.MinTurn, .Most = lower.Range.MaxTurn,
             .Clip = std::clamp(TwistAbout(zero.Conjugate() * lower.Turned, lower.Range.Axis), lower.Range.MinTurn,
                                lower.Range.MaxTurn) };
}

// It bends on in the plane the clip bends it in, and never through straight to the other side.
Elbow ConedElbow(const LimbBone& lower, const Vec3d& upperArm, const Vec3d& arm)
{
    const Vec3d plain = (lower.Held * lower.Rest).RotateVector(lower.Range.Axis.Cross(lower.Range.Toward));
    const Vec3d across = upperArm.Cross(arm);
    constexpr float kStraight = 1.0e-3f;
    const float lengths = upperArm.Magnitude() * arm.Magnitude();
    const bool straight = across.Magnitude() <= kStraight * lengths;
    const float bent = straight ? 0.0f : std::atan2(across.Magnitude(), upperArm.Dot(arm));
    return { .Pin = straight ? plain : across.Normalized(), .Zero = lower.Turned, .Arm = arm, .Least = -bent,
             .Most = kHalfTurn - bent };
}

// The turn at which the arm reaches `reach` along `way` (their dot product), or as near that as the pin allows. Of two
// the nearer to the clip's.
float TurnThatReaches(const Elbow& elbow, const Vec3d& way, float reach)
{
    const Vec3d along = elbow.Pin * elbow.Pin.Dot(elbow.Arm);
    const float ahead = way.Dot(elbow.Arm - along);
    const float aside = way.Dot(elbow.Pin.Cross(elbow.Arm));
    const float furthest = std::hypot(ahead, aside);
    if (!(furthest > 0.0f))
        return elbow.Clip;
    const float at = std::atan2(aside, ahead);
    const float asked = std::clamp((reach - way.Dot(along)) / furthest, -1.0f, 1.0f);
    const float either = std::acos(asked);
    std::optional<float> best;
    for (const float turn : { at + either, at - either })
        for (const float round : { turn - 2.0f * kHalfTurn, turn, turn + 2.0f * kHalfTurn })
            if (round >= elbow.Least && round <= elbow.Most
                && (!best || std::abs(round - elbow.Clip) < std::abs(*best - elbow.Clip)))
                best = round;
    if (best)
        return *best;
    const auto off = [&](float turn) { return std::abs(std::cos(turn - at) - asked); };
    return off(elbow.Least) <= off(elbow.Most) ? elbow.Least : elbow.Most;
}
} // namespace

Quatf HeldWithinRange(const LimbBone& bone, const Quatf& held, const Quatf& turned)
{
    const Quatf rests = held * bone.Rest;
    return (rests * WithinRange(bone.Range, (rests.Conjugate() * turned).Normalized())).Normalized();
}

LimbReach ReachWithTwoBones(const LimbBone& upper, const LimbBone& lower, const Vec3d& end, const Vec3d& goal)
{
    const Vec3d upperArm = lower.At - upper.At;
    const Vec3d arm = end - lower.At;
    const Vec3d toGoal = goal - upper.At;
    const float length = upperArm.Magnitude() + arm.Magnitude();
    const Elbow elbow = lower.Range.Kind == JointRangeKind::Hinge ? HingedElbow(lower, arm)
                                                                  : ConedElbow(lower, upperArm, arm);

    // Solved with the upper bone as the clip has it, and `turn` then takes both to where they go.
    Quatf turn = Quatf::Identity();
    Quatf bent;
    Vec3d reached;
    const auto bendTo = [&](float angle) {
        bent = HeldWithinRange(lower, lower.Held, elbow.At(angle));
        reached = upperArm + bent.RotateVector(lower.Turned.Conjugate().RotateVector(arm));
    };
    bendTo(TurnThatReaches(elbow, upperArm,
                           0.5f * (toGoal.SqrMagnitude() - upperArm.SqrMagnitude() - arm.SqrMagnitude())));
    float left = kEndless;
    for (int round = 0; round < kMostReachRounds; ++round)
    {
        const Vec3d now = turn.RotateVector(reached);
        const Quatf aimed = ShortestTurn(UnitOr(now, Vec3d::Up()), UnitOr(toGoal, UnitOr(now, Vec3d::Up())),
                                         turn.RotateVector(elbow.Pin))
                          * turn * upper.Turned;
        turn = (HeldWithinRange(upper, upper.Held, aimed) * upper.Turned.Conjugate()).Normalized();
        left = (turn.RotateVector(reached) - toGoal).Magnitude();
        if (left <= kNearEnough * length || round + 1 == kMostReachRounds)
            break;
        bendTo(TurnThatReaches(elbow, turn.Conjugate().RotateVector(toGoal) - upperArm, kEndless));
    }
    return { .Upper = (turn * upper.Turned).Normalized(), .Lower = (turn * bent).Normalized(),
             .Short = (turn.RotateVector(reached) - toGoal).Magnitude() };
}

float TurnChainToFace(std::span<const LimbBone> chain, const Vec3d& facing, const Vec3d& goal, const Vec3d& up,
                      std::span<Quatf> turned)
{
    const Vec3d carried = chain.back().Turned.Conjugate().RotateVector(facing);
    // From each bone as the clip has it to what holds the next.
    const auto heldBy = [&](std::size_t bone) {
        return bone == 0 ? chain[0].Held
                         : turned[bone - 1] * chain[bone - 1].Turned.Conjugate() * chain[bone].Held;
    };
    const auto turnFrom = [&](std::size_t first, const Quatf& by) {
        Quatf turn = by;
        for (std::size_t bone = first; bone < chain.size(); ++bone)
        {
            const Quatf was = turned[bone];
            turned[bone] = HeldWithinRange(chain[bone], heldBy(bone), turn * was);
            turn = turned[bone] * was.Conjugate();
        }
    };
    for (std::size_t bone = 0; bone < chain.size(); ++bone)
        turned[bone] = chain[bone].Turned;
    turnFrom(0, Quatf::Identity());

    const auto left = [&] { return ShortestTurn(turned.back().RotateVector(carried), goal, up); };
    const auto radians = [](const Quatf& turn) { return 2.0f * std::acos(std::min(std::abs(turn.W), 1.0f)); };
    for (int round = 0; round < kMostFacingRounds && radians(left()) > kFacesNearEnough; ++round)
        for (std::size_t bone = 0; bone < chain.size(); ++bone)
            turnFrom(bone, Quatf::Slerp(Quatf::Identity(), left(), 1.0f / static_cast<float>(chain.size() - bone)));
    return radians(left());
}
