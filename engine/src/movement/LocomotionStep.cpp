#include <movement/LocomotionStep.h>

#include <movement/components/MotionChannels.h>

#include <cmath>

Vec3d UnitUpOr(const Vec3d& answered, const Vec3d& own)
{
    constexpr float unitRounding = 1.0e-6f;
    if (std::abs(answered.SqrMagnitude() - 1.0f) <= unitRounding)
        return answered;
    // In double, where the square of no finite float vanishes or overflows.
    const double x = answered.X, y = answered.Y, z = answered.Z;
    const double length = std::sqrt(x * x + y * y + z * z);
    if (!std::isfinite(length) || length == 0.0)
        return own;
    return Vec3d(static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length));
}

LocomotionOutput RunLocomotionStep(LocomotionStepFn step, const World& world, EntityId entity,
                                   const LocomotionStepInput& input)
{
    LocomotionOutput output = step(world, entity, input);
    output.UpAxis = UnitUpOr(output.UpAxis, input.Fall.Up);
    return output;
}
