#include "authoring/AnatomyCones.h"

#include "authoring/AnatomyAngles.h"

#include <anatomy/AnatomyData.h>
#include <math/geometry/2d/ConvexOutline.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
// A cone at least this wide one way as the other is made round.
constexpr float kAboutEven = 0.8f;
constexpr float kQuarterTurn = 0.5f * std::numbers::pi_v<float>;

// Across, for a cone this wide toward to allow every lean. Endless where none does.
float LeastAcross(float toward, std::span<const UsedLean> leans)
{
    float across = 0.0f;
    for (const UsedLean& used : leans)
        across = std::max(across, LeastAcross(toward, AxisLean{ .Angle = std::max(used.Lean.Angle - kAngleRounding, 0.0f),
                                                                .Way = used.Lean.Way }));
    return across;
}
} // namespace

bool IsRound(const AnatomyJoint& cone)
{
    return cone.Swing == cone.SwingAcross;
}

SwingLimit SwingLimitOf(const AnatomyJoint& cone)
{
    return { .Toward = cone.Swing, .Across = cone.SwingAcross };
}

float OvalTurnOf(const AnatomyJoint& cone)
{
    const Vec3d plain = PlainTowardOf(cone.Axis);
    return std::atan2(cone.Toward.Dot(cone.Axis.Cross(plain)), cone.Toward.Dot(plain));
}

void SetOvalTurn(AnatomyJoint& cone, float radians)
{
    cone.Toward = Leant(cone.Axis, PlainTowardOf(cone.Axis), { .Angle = kQuarterTurn, .Way = radians });
}

std::vector<UsedLean> OutermostOf(std::span<const AxisLean> leans)
{
    std::vector<Vec2d> laidOut;
    for (const AxisLean& lean : leans)
        laidOut.push_back(HalfSinesOf(lean));
    std::vector<UsedLean> outermost;
    for (const std::size_t at : ConvexOutlineOf(laidOut))
        outermost.push_back({ .Lean = leans[at], .At = at });
    return outermost;
}

float FurthestLeanOf(std::span<const UsedLean> leans)
{
    float furthest = 0.0f;
    for (const UsedLean& used : leans)
        furthest = std::max(furthest, used.Lean.Angle);
    return furthest;
}

SwingLimit WidenedTo(const SwingLimit& limit, std::span<const UsedLean> leans)
{
    if (std::ranges::none_of(leans, [&](const UsedLean& used) { return PastSwing(limit, used.Lean) > kAngleRounding; }))
        return limit;
    if (limit.Toward == limit.Across)
    {
        const float swing = UpToAWholeDegree(FurthestLeanOf(leans));
        return { .Toward = swing, .Across = swing };
    }
    // The least more of both widths together.
    SwingLimit least{ .Toward = kWidestAngle, .Across = kWidestAngle };
    for (float toward = limit.Toward;; toward = UpToAWholeDegree(toward + 2.0f * kAngleRounding))
    {
        const float needed = LeastAcross(toward, leans);
        const float across = std::max(limit.Across, UpToAWholeDegree(needed));
        if (std::isfinite(needed) && toward + across < least.Toward + least.Across)
            least = { .Toward = toward, .Across = across };
        if (toward >= kWidestAngle)
            return least;
    }
}

void FitCone(AnatomyJoint& cone, std::span<const UsedLean> leans)
{
    const auto furthest = std::ranges::max_element(leans, {}, [](const UsedLean& used) { return used.Lean.Angle; });
    cone.Swing = WithRoom(FurthestLeanOf(leans));
    cone.SwingAcross = cone.Swing;
    if (furthest == leans.end())
        return;
    std::vector<UsedLean> along(leans.begin(), leans.end());
    for (UsedLean& used : along)
        used.Lean.Way -= furthest->Lean.Way;
    const float across = WithRoom(LeastAcross(cone.Swing, along));
    if (across >= cone.Swing * kAboutEven)
        return;
    cone.SwingAcross = across;
    cone.Toward = Leant(cone.Axis, cone.Toward, { .Angle = kQuarterTurn, .Way = furthest->Lean.Way });
}
