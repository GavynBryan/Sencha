#pragma once

#include <math/geometry/3d/SwingTwist.h>

#include <cstddef>
#include <span>
#include <vector>

struct AnatomyJoint;

// The oval a cone is, and how one is fitted to how far clips lean a part.

[[nodiscard]] bool IsRound(const AnatomyJoint& cone);
[[nodiscard]] SwingLimit SwingLimitOf(const AnatomyJoint& cone);
// How far the oval is turned about its axis from the way a cone that does not say is wide, in radians either way.
[[nodiscard]] float OvalTurnOf(const AnatomyJoint& cone);
void SetOvalTurn(AnatomyJoint& cone, float radians);

struct UsedLean
{
    AxisLean Lean;
    std::size_t At = 0; // of the turns it was read from
};
// The corners of the outline round every lean, as HalfSinesOf lays them out. A cone that allows these allows them all.
[[nodiscard]] std::vector<UsedLean> OutermostOf(std::span<const AxisLean> leans);
[[nodiscard]] float FurthestLeanOf(std::span<const UsedLean> leans);

// In radians, and less than none for a lean it allows.
[[nodiscard]] inline float PastSwing(const SwingLimit& limit, const AxisLean& lean)
{
    return lean.Angle - MostLean(limit, lean.Way);
}
// Moved out to whole degrees no further than allows every lean. A round one stays round.
[[nodiscard]] SwingLimit WidenedTo(const SwingLimit& limit, std::span<const UsedLean> leans);
// Makes the cone, whose ways the leans are measured by, allow them with room to spare: an oval along the furthest of
// them, or a round one where they go about as far every way.
void FitCone(AnatomyJoint& cone, std::span<const UsedLean> leans);
