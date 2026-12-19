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

    movement::AccelerateToward(planarVelocity, ProjectOntoPlane(input.Intent.WishDir, output.UpAxis), tuning.MaxSpeed,
                               tuning.WishSpeedCap, tuning.Acceleration, dt);

    const float kept = movement::KeptThroughDrag(tuning.Drag, dt);
    planarVelocity *= kept;
    upVelocity *= kept;

    upVelocity += input.Fall.Acceleration().Dot(output.UpAxis) * output.GravityScale * dt;
    if (support.Kind == SupportKind::Stable && upVelocity < 0.0f)
        upVelocity = 0.0f;

    output.Velocity = planarVelocity + output.UpAxis * upVelocity;
    return output;
}
