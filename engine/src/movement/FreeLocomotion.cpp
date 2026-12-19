#include <movement/FreeLocomotion.h>

#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/UnitOr.h>
#include <movement/MovementIntent.h>
#include <movement/MovementStep.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MovementTuning.h>

#include <algorithm>
#include <cmath>

LocomotionOutput StepFreeLocomotion(const LocomotionStepInput& input)
{
    const KinematicState& kinematic = input.Motion;
    const SupportState& support = input.Support;
    const ResolvedMovementTuning& tuning = input.Tuning;
    const float dt = input.DeltaSeconds;

    LocomotionOutput output;
    output.UpAxis = UnitOr(input.Fall.Up, Vec3d::Up());
    output.GravityScale = std::isfinite(tuning.GravityScale) ? tuning.GravityScale : 1.0f;
    output.SpeedLimit = tuning.SpeedLimit;

    if (!(dt > 0.0f) || !std::isfinite(dt))
    {
        output.Velocity = support.Kind == SupportKind::Stable
            ? kinematic.Velocity - support.SurfaceVelocity
            : kinematic.Velocity;
        return output;
    }

    Vec3d relativeVelocity = support.Kind == SupportKind::Stable
        ? kinematic.Velocity - support.SurfaceVelocity
        : kinematic.Velocity;

    Vec3d planarVelocity = ProjectOntoPlane(relativeVelocity, output.UpAxis);
    float upVelocity = relativeVelocity.Dot(output.UpAxis);

    if (tuning.Friction > 0.0f)
    {
        movement::ApplyFriction(
            planarVelocity,
            tuning.Friction,
            std::max(0.0f, tuning.StopSpeed),
            dt);
    }

    Vec3d planarWish = ProjectOntoPlane(input.Intent.WishDir, output.UpAxis);
    const float wishMagnitude = planarWish.Magnitude();
    if (wishMagnitude > movement::kEpsilon)
    {
        const Vec3d wishDirection = planarWish * (1.0f / wishMagnitude);
        const float inputStrength = std::clamp(wishMagnitude, 0.0f, 1.0f);
        const float authoredWishSpeed = std::max(0.0f, tuning.MaxSpeed) * inputStrength;
        const float acceleratedWishSpeed = tuning.WishSpeedCap > 0.0f
            ? std::min(authoredWishSpeed, tuning.WishSpeedCap)
            : authoredWishSpeed;
        movement::Accelerate(
            planarVelocity,
            wishDirection,
            acceleratedWishSpeed,
            std::max(0.0f, tuning.Acceleration),
            dt);
    }

    if (tuning.Drag > 0.0f)
    {
        const float decay = std::exp(-tuning.Drag * dt);
        planarVelocity *= decay;
        upVelocity *= decay;
    }

    upVelocity += input.Fall.Acceleration().Dot(output.UpAxis) * output.GravityScale * dt;
    if (support.Kind == SupportKind::Stable && upVelocity < 0.0f)
        upVelocity = 0.0f;

    output.Velocity = planarVelocity + output.UpAxis * upVelocity;
    return output;
}
