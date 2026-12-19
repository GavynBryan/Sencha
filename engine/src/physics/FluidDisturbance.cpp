#include <physics/FluidDisturbance.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr float kWaterDensity = 1000.0f;
// The root of mass times speed that is half as hard as a disturbance gets: 75 kg at 1.7 m/s.
constexpr float kHalfHard = 15.0f;
// Moving about in the surface pushes it aside, where going through it makes a hole.
constexpr float kStirred = 0.35f;

// A wave's height grows with the root of the energy that made it, so with the root of the mass.
float HardnessOf(float mass, float speed)
{
    const float push = std::sqrt(std::max(mass, 0.0f)) * speed;
    return push / (push + kHalfHard);
}

bool ChangesSides(float before, float after)
{
    return (before > 0.0f) != (after > 0.0f);
}
} // namespace

float FluidMassDisplaced(float radius)
{
    return kWaterDensity * 4.0f / 3.0f * std::numbers::pi_v<float> * radius * radius * radius;
}

std::optional<FluidDisturbance> DisturbanceOf(const Plane& surface, const FluidMover& mover, float seconds)
{
    const float before = surface.SignedDistanceTo(mover.From);
    const float after = surface.SignedDistanceTo(mover.To);
    if (std::min(before, after) > mover.HalfHeight || std::max(before, after) < -mover.HalfHeight)
        return std::nullopt;
    const bool crossed = ChangesSides(before - mover.HalfHeight, after - mover.HalfHeight)
        || ChangesSides(before + mover.HalfHeight, after + mover.HalfHeight);
    const Vec3d moved = mover.To - mover.From;
    // A small fast thing is over the surface at one tick and well under it by the next.
    const float through = ChangesSides(before, after) ? before / (before - after) : 1.0f;
    const Vec3d at = mover.From + moved * through;
    const float speed = crossed ? std::abs(after - before) / seconds : std::max(moved.Magnitude() / seconds, mover.Stir);
    return FluidDisturbance{ .Point = at - surface.Normal * surface.SignedDistanceTo(at),
                             .Strength = HardnessOf(mover.Mass, speed) * (crossed ? 1.0f : kStirred),
                             .Crossed = crossed };
}
