#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <physics/CharacterMover.h>
#include <physics/components/CharacterController.h>

#include <algorithm>

// Metres past its capsule that one update of a character's mover reads, each way along its up axis.
struct CharacterProbe
{
    float Above = 0.0f;
    float Below = 0.0f;
    float Beside = 0.0f;
};

[[nodiscard]] constexpr CharacterProbe CharacterProbeOf(const CharacterController& shape)
{
    const float contacts = std::max(0.0f, shape.SkinWidth) + CharacterMover::ContactScanDistance;
    return CharacterProbe{ .Above = contacts + std::max(0.0f, shape.StepHeight),
                           .Below = contacts + std::max(0.0f, shape.GroundSnapDistance),
                           .Beside = contacts + CharacterMover::StairForwardTest };
}

// Metres past an aperture's rectangle, and either side of its plane, that a mover reads
// while its capsule touches the plane within the rectangle and moves `travel` metres.
[[nodiscard]] constexpr float CharacterApertureReach(const CharacterController& shape, float travel)
{
    const CharacterProbe probe = CharacterProbeOf(shape);
    const float longest = std::max(shape.Height, 2.0f * shape.Radius) + 2.0f * ApertureTolerance::ClearHysteresis;
    return longest + std::max({ probe.Above, probe.Below, probe.Beside }) + travel;
}
