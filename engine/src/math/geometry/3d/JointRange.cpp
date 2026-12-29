#include <math/geometry/3d/JointRange.h>

#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/ShortestTurn.h>

#include <algorithm>

Vec3d PlainTowardOf(const Vec3d& axis)
{
    return OrthonormalBasisOf(axis).first;
}

SwingLimit SwingLimitOf(const JointRange& cone)
{
    return { .Toward = cone.Swing, .Across = cone.SwingAcross };
}

Quatf TurnFromBound(const Quatf& bone, const Quatf& held, const Quatf& boundBone, const Quatf& boundHeld)
{
    const Quatf resting = boundHeld.Conjugate() * boundBone;
    return (resting.Conjugate() * (held.Conjugate() * bone)).Normalized();
}

Quatf WithinRange(const JointRange& range, const Quatf& turn)
{
    if (range.Kind == JointRangeKind::Stiff)
        return Quatf::Identity();
    const float asked = TwistAbout(turn, range.Axis);
    const float twist = std::clamp(asked, range.MinTurn, range.MaxTurn);
    if (range.Kind == JointRangeKind::Hinge)
        return Quatf::FromAxisAngle(range.Axis, twist);
    AxisLean lean = LeanOf(turn, range.Axis, range.Toward);
    const float most = MostLean(SwingLimitOf(range), lean.Way);
    if (twist == asked && lean.Angle <= most)
        return turn;
    lean.Angle = std::min(lean.Angle, most);
    const Quatf swing = ShortestTurn(range.Axis, Leant(range.Axis, range.Toward, lean), range.Toward);
    return (swing * Quatf::FromAxisAngle(range.Axis, twist)).Normalized();
}
