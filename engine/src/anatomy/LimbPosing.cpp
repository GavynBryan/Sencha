#include <anatomy/LimbPosing.h>

#include <anatomy/AnatomyBinding.h>
#include <anatomy/PosedAnatomyShapes.h>
#include <anatomy/PosedLimbs.h>
#include <anim/AnimationClipSampling.h>
#include <anim/LimbSolver.h>
#include <math/Angle.h>
#include <math/Smoothing.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/RotationVector.h>
#include <math/geometry/3d/ShortestTurn.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>
#include <optional>

namespace
{
// Of what is left. An approach never ends by itself.
constexpr float kArrived = 1.0e-3f;
// Beyond this a head that is turned one way stays so, however short the other way round is.
constexpr float kNearlyBehind = ToRadians(160.0f);
// The level part of a unit direction, ten degrees off the vertical.
constexpr float kLeastLevelToFace = 0.17f;
// An eased turn past half a turn is aimed short of it, or the neck would take the other way round to it.
constexpr float kShortOfBehind = std::numbers::pi_v<float> - 0.01f;
constexpr float kFacesAsAsked = 2.0e-3f; // radians
constexpr float kWorthAnotherPass = 1.0e-4f; // of the leg's length
constexpr float kSameUp = 0.9999f; // cosine

Vec3d PlaceOf(const Mat4& joint)
{
    return Vec3d(joint.Data[0][3], joint.Data[1][3], joint.Data[2][3]);
}

float ApproachFactor(const LimbPoseInput& input, float time)
{
    return static_cast<float>(ExponentialApproachFactor(input.Seconds, time));
}

void EaseShare(LimbEase& ease, bool wanted, float approach)
{
    const float to = wanted ? 1.0f : 0.0f;
    ease.Share += (to - ease.Share) * approach;
    if (std::abs(to - ease.Share) < kArrived)
        ease.Share = to;
}

struct LimbPoser
{
    const LimbPoseInput& Input;
    LimbPoseScratch& Scratch;
    std::vector<Mat4>& Joints = Scratch.Joints;
    bool Stale = false; // a limb moved since `Joints` were built

    void BuildJoints()
    {
        BuildPosedModelTransforms(*Input.Skeleton, Input.Pose, Joints);
        Scratch.Turns.assign(Joints.size(), std::nullopt);
        Stale = false;
    }

    [[nodiscard]] const Quatf& TurnOf(std::size_t joint) const
    {
        std::optional<Quatf>& turn = Scratch.Turns[joint];
        if (!turn)
            turn = Transform3f::FromMat4(Joints[joint]).Rotation;
        return *turn;
    }

    [[nodiscard]] Vec3d TipMiddle(const AnatomyBoundLimb& limb) const
    {
        return Joints[limb.Tip].TransformPoint(limb.TipMiddle);
    }

    [[nodiscard]] float HeightOf(const Vec3d& point) const { return point.Dot(Input.Up) - Input.Floor; }

    // How high the plane is straight above or below `point`, over the clips' ground.
    [[nodiscard]] float HeightUnder(const Vec3d& point, const Vec3d& on, const Vec3d& normal) const
    {
        return HeightOf(point) + (on - point).Dot(normal) / normal.Dot(Input.Up);
    }

    [[nodiscard]] float ShownGround(const AnatomyBoundLimb& limb, const LimbEase& ease) const
    {
        const float furthest = kFootFindsGroundWithin * limb.Length;
        return std::clamp(HeightUnder(TipMiddle(limb), ease.At, ease.Normal) + ease.Lag.Dot(Input.Up), -furthest, furthest);
    }

    void EasePlant(const AnatomyBoundLimb& limb, const LimbAim& aim, LimbEase& ease) const
    {
        const float approach = ApproachFactor(Input, Input.Times.Plant);
        const bool fresh = ease.Share == 0.0f;
        // Ground that was found stays where it is in the world. One no longer found goes with the character.
        if (ease.Goal != 0)
        {
            ease.At = Input.FromLastTick.TransformPoint(ease.At);
            ease.Normal = Input.FromLastTick.Rotation.RotateVector(ease.Normal);
            ease.Turn = Input.FromLastTick.Rotation.RotateVector(ease.Turn);
        }
        if (aim.Goal != 0)
        {
            const float shown = fresh ? 0.0f : ShownGround(limb, ease);
            const float found = HeightUnder(TipMiddle(limb), aim.Point, aim.Normal);
            const Vec3d tilt = RotationVectorOf(ShortestTurn(Input.Up, aim.Normal, Vec3d::Right()));
            ease.At = aim.Point;
            ease.Normal = aim.Normal;
            ease.Lag = Input.Up * (fresh ? 0.0f : (shown - found) * (1.0f - approach));
            ease.Turn = fresh ? tilt : ease.Turn + (tilt - ease.Turn) * approach;
        }
        ease.Goal = aim.Goal;
        EaseShare(ease, aim.Goal != 0, approach);
    }

    // Ground is kept against an up. Under another, all it still says is how high each foot was shown.
    void TakeUp()
    {
        const Vec3d kept = Input.State->Up;
        Input.State->Up = Input.Up;
        if (kept == Vec3d::Zero() || kept.Dot(Input.Up) >= kSameUp)
            return;
        for (std::size_t at = 0; at < Input.Anatomy->Limbs.size(); ++at)
        {
            const AnatomyBoundLimb& limb = Input.Anatomy->Limbs[at];
            LimbEase& ease = Input.State->Limbs[at];
            if (limb.Does != AnatomyLimbUse::Plants || ease.Share == 0.0f)
                continue;
            const Vec3d middle = TipMiddle(limb);
            ease.At = middle + Input.Up * (ease.Ground - HeightOf(middle));
            ease.Normal = Input.Up;
            ease.Lag = Vec3d::Zero();
            ease.Goal = 0; // it is in this tick's space already
        }
    }

    // How far the whole figure moves so that the foot over the lowest ground reaches it.
    [[nodiscard]] float EasePlants()
    {
        std::optional<float> lowest;
        for (std::size_t at = 0; at < Input.Anatomy->Limbs.size(); ++at)
        {
            const AnatomyBoundLimb& limb = Input.Anatomy->Limbs[at];
            LimbEase& ease = Input.State->Limbs[at];
            if (limb.Does != AnatomyLimbUse::Plants)
                continue;
            EasePlant(limb, Input.Aims[at], ease);
            ease.Ground = ease.Share > 0.0f ? ShownGround(limb, ease) : 0.0f;
            const float ground = ease.Share * ease.Ground;
            lowest = std::min(lowest.value_or(ground), ground);
        }
        return lowest.value_or(0.0f);
    }

    void MoveFigure(const Vec3d& by)
    {
        for (std::size_t joint = 0; joint < Joints.size(); ++joint)
        {
            if (Input.Skeleton->Joints[joint].ParentIndex < 0)
                Input.Pose[joint].Position += by;
            for (int axis = 0; axis < 3; ++axis)
                Joints[joint].Data[axis][3] += by[axis];
        }
    }

    [[nodiscard]] LimbBone BoneOf(const AnatomyBoundBend& bend) const
    {
        return { .At = PlaceOf(Joints[bend.Joint]), .Turned = TurnOf(bend.Joint),
                 .Held = TurnOf(bend.Holder), .Rest = bend.Rest, .Range = bend.Range };
    }

    // Each bone `share` of the way from the clip's turn against its holder to the solved one, and with it whatever the
    // limb carries.
    void Settle(const AnatomyBoundLimb& limb, std::span<const LimbBone> bones, std::span<const Quatf> solved, float share)
    {
        std::vector<Transform3f>& moves = Scratch.Moves;
        moves.assign(1, Transform3f::Identity());
        Quatf solvedBefore;
        for (std::size_t bend = 0; bend < bones.size(); ++bend)
        {
            const LimbBone& bone = bones[bend];
            const Quatf against = (solvedBefore * bone.Held).Conjugate() * solved[bend];
            const Quatf clip = bone.Held.Conjugate() * bone.Turned;
            const Transform3f holder = moves[bend];
            const Quatf turned = holder.Rotation * bone.Held * (share < 1.0f ? Quatf::Slerp(clip, against, share) : against);
            const Quatf turn = (turned * bone.Turned.Conjugate()).Normalized();
            moves.push_back({ holder.TransformPoint(bone.At) - turn.RotateVector(bone.At), turn, Vec3d::One() });
            solvedBefore = solved[bend] * bone.Turned.Conjugate();
        }
        for (const AnatomyLimbSeam& seam : limb.Seams)
        {
            Transform3f& local = Input.Pose[seam.Joint];
            const Transform3f& move = moves[seam.Move];
            const Transform3f& under = moves[seam.ParentMove];
            const Quatf turned = move.Rotation * TurnOf(seam.Joint);
            const Mat4* parent = seam.Parent >= 0 ? &Joints[static_cast<std::size_t>(seam.Parent)] : nullptr;
            const Quatf held =
                parent != nullptr ? under.Rotation * TurnOf(static_cast<std::size_t>(seam.Parent)) : Quatf::Identity();
            local.Rotation = (held.Conjugate() * turned).Normalized();
            if (seam.TurnsInPlace)
                continue;
            const Vec3d place = under.InverseTransformPoint(move.TransformPoint(PlaceOf(Joints[seam.Joint])));
            local.Position = parent != nullptr ? parent->AffineInverse().TransformPoint(place) : place;
        }
        Stale = true;
    }

    // `dropped` is how far the figure was moved up, so that the clip's own foot is where its ground was.
    void Plant(const AnatomyBoundLimb& limb, const LimbEase& ease, float dropped)
    {
        const std::array<LimbBone, 2> leg{ BoneOf(limb.Bends[0]), BoneOf(limb.Bends[1]) };
        const bool footTurns = limb.Bends.size() > 2;
        std::array<LimbBone, 3> bones{ leg[0], leg[1], footTurns ? BoneOf(limb.Bends[2]) : LimbBone{} };
        const Mat4& foot = Joints[limb.Tip];
        const Vec3d ankle = PlaceOf(foot);
        const Quatf tilt = TurnOfRotationVector(ease.Turn);
        const Vec3d normal = tilt.RotateVector(Input.Up);
        const Vec3d middle = TipMiddle(limb);
        const Vec3d ground = middle + Input.Up * (ShownGround(limb, ease) - HeightOf(middle));
        const float rises = HeightUnder(ankle, ground, normal);
        const float level = TipReachesAlong(*Input.Anatomy, limb, foot, -Input.Up);

        std::array<Quatf, 3> solved;
        float sole = level;
        for (int pass = 0; pass < 2; ++pass)
        {
            const Vec3d goal = ankle + Input.Up * (rises - dropped + sole / normal.Dot(Input.Up) - level);
            const LimbReach reach = ReachWithTwoBones(leg[0], leg[1], ankle, goal);
            solved = { reach.Upper, reach.Lower, {} };
            const Quatf carried = reach.Lower * leg[1].Turned.Conjugate();
            if (footTurns)
                solved[2] = HeldWithinRange(bones[2], carried * bones[2].Held, tilt * bones[2].Turned);
            const Quatf turned = footTurns ? solved[2] * bones[2].Turned.Conjugate() : carried;
            const float reaches = TipReachesAlong(*Input.Anatomy, limb, foot, -turned.Conjugate().RotateVector(normal));
            if (std::abs(reaches - sole) <= kWorthAnotherPass * limb.Length)
                break;
            sole = reaches;
        }
        Settle(limb, std::span(bones).first(limb.Bends.size()), std::span(solved).first(limb.Bends.size()), ease.Share);
    }

    // Another goal is a jump, and so is the same one going faster than the whole limb in the time a reach takes.
    void LagBehind(const AnatomyBoundLimb& limb, const LimbAim& aim, LimbEase& ease) const
    {
        const Vec3d moved = aim.Point - ease.At;
        const float follows = aim.Goal == ease.Goal ? limb.Length * Input.Seconds : 0.0f;
        const float takes = moved.Magnitude() * Input.Times.Reach;
        if (takes > follows)
            ease.Lag -= moved * (1.0f - follows / takes);
    }

    void Reach(const AnatomyBoundLimb& limb, const LimbAim& aim, LimbEase& ease)
    {
        const float approach = ApproachFactor(Input, Input.Times.Reach);
        if (aim.Goal != 0)
        {
            if (ease.Share == 0.0f)
                ease.Lag = Vec3d::Zero();
            else
                LagBehind(limb, aim, ease);
            ease.At = aim.Point;
        }
        ease.Lag = ease.Lag * (1.0f - approach);
        ease.Goal = aim.Goal;
        EaseShare(ease, aim.Goal != 0, approach);
        if (ease.Share == 0.0f)
            return;
        const std::array<LimbBone, 2> arm{ BoneOf(limb.Bends[0]), BoneOf(limb.Bends[1]) };
        const LimbReach reach = ReachWithTwoBones(arm[0], arm[1], TipMiddle(limb), ease.At + ease.Lag);
        const std::array<Quatf, 2> solved{ reach.Upper, reach.Lower };
        Settle(limb, arm, solved, ease.Share);
    }

    // A look's turn is yaw and pitch against the character's up, so that easing toward a goal the neck cannot make
    // never drifts off the nearest it can.
    [[nodiscard]] AimAngles AimOfFacing(const Vec3d& direction) const
    {
        return AimAlong(ShortestTurnFromUp(Input.Up).Conjugate().RotateVector(direction));
    }

    [[nodiscard]] Vec3d FacingOfAim(float yaw, float pitch) const
    {
        const Quatf level = Quatf::FromPitchYawRoll(pitch, yaw, 0.0f);
        return ShortestTurnFromUp(Input.Up).RotateVector(level.RotateVector(Vec3d::Forward()));
    }

    // What takes `clip` onto `goal`, as (yaw, pitch), going round from the side already `turned` to.
    [[nodiscard]] Vec3d TurnToward(const AimAngles& clip, const Vec3d& goal, const Vec3d& turned) const
    {
        const AimAngles wanted = AimOfFacing(goal);
        // Straight overhead or underfoot is no way round at all.
        if (Input.Up.Cross(goal).Magnitude() < kLeastLevelToFace)
            return Vec3d(turned.X, wanted.Pitch - clip.Pitch, 0.0f);
        float yaw = ShorterWayRound(wanted.Yaw - clip.Yaw);
        if (std::abs(yaw) >= kNearlyBehind && yaw * turned.X < 0.0f)
            yaw -= std::copysign(2.0f * std::numbers::pi_v<float>, yaw);
        return Vec3d(yaw, wanted.Pitch - clip.Pitch, 0.0f);
    }

    void Look(const AnatomyBoundLimb& limb, const LimbAim& aim, LimbEase& ease)
    {
        const float approach = ApproachFactor(Input, Input.Times.Look);
        const Vec3d facing = TurnOf(limb.Tip).RotateVector(limb.Facing);
        const AimAngles clip = AimOfFacing(facing);
        if (aim.Goal != 0)
        {
            const Vec3d wanted = TurnToward(clip, UnitOr(aim.Point - TipMiddle(limb), facing), ease.Turn);
            ease.Turn = ease.Share == 0.0f ? wanted : ease.Turn + (wanted - ease.Turn) * approach;
        }
        ease.Goal = aim.Goal;
        EaseShare(ease, aim.Goal != 0, approach);
        if (ease.Share == 0.0f)
            return;
        std::vector<LimbBone>& bones = Scratch.Bones;
        bones.clear();
        for (const AnatomyBoundBend& bend : limb.Bends)
            bones.push_back(BoneOf(bend));
        Scratch.Turned.resize(bones.size());
        const Vec3d goal = FacingOfAim(clip.Yaw + std::clamp(ease.Turn.X, -kShortOfBehind, kShortOfBehind),
                                       clip.Pitch + ease.Turn.Y);
        const float left = TurnChainToFace(bones, facing, goal, Input.Up, Scratch.Turned);
        // What the neck has no room for is not something it has to turn back through.
        if (left > kFacesAsAsked)
        {
            const Vec3d carried = bones.back().Turned.Conjugate().RotateVector(facing);
            const AimAngles reached = AimOfFacing(Scratch.Turned.back().RotateVector(carried));
            ease.Turn = Vec3d(ease.Turn.X + ShorterWayRound(reached.Yaw - clip.Yaw - ease.Turn.X),
                              reached.Pitch - clip.Pitch, 0.0f);
        }
        Settle(limb, bones, Scratch.Turned, ease.Share);
    }

    void Pose(const AnatomyBoundLimb& limb, const LimbAim& aim, LimbEase& ease, float dropped)
    {
        if (Stale && limb.HangsFromAnother)
            BuildJoints();
        switch (limb.Does)
        {
        case AnatomyLimbUse::Plants:
            if (ease.Share > 0.0f)
                Plant(limb, ease, dropped);
            break;
        case AnatomyLimbUse::Reaches:
            Reach(limb, aim, ease);
            break;
        case AnatomyLimbUse::Looks:
            Look(limb, aim, ease);
            break;
        case AnatomyLimbUse::None:
            break;
        }
        if (ease.Share == 0.0f)
            ease = {};
    }
};
} // namespace

float TipReachesAlong(const AnatomyBinding& anatomy, const AnatomyBoundLimb& limb, const Mat4& tip, const Vec3d& way)
{
    float furthest = 0.0f;
    for (std::size_t s = 0; s < limb.TipShapes; ++s)
    {
        const AnatomyBoundShape& shape = anatomy.Shapes[limb.FirstTipShape + s];
        const Transform3f place = JointInMetres(tip, shape.UnitsPerMetre);
        const Vec3d along = place.Scale.ScaledBy(place.Rotation.Conjugate().RotateVector(way));
        const float metres = along.Magnitude();
        if (metres > 0.0f)
            furthest = std::max(furthest, metres * CollisionShapeReach(shape.Shape, along / metres));
    }
    return furthest;
}

void PoseLimbs(const LimbPoseInput& input, LimbPoseScratch& scratch)
{
    LimbPoser poser{ .Input = input, .Scratch = scratch };
    poser.BuildJoints();
    poser.TakeUp();
    const float dropped = poser.EasePlants();
    if (dropped != 0.0f)
        poser.MoveFigure(input.Up * dropped);
    const std::vector<AnatomyBoundLimb>& limbs = input.Anatomy->Limbs;
    assert(limbs.size() <= kMostAnatomyLimbs);
    for (std::size_t limb = 0; limb < limbs.size(); ++limb)
        poser.Pose(limbs[limb], input.Aims[limb], input.State->Limbs[limb], dropped);
}
