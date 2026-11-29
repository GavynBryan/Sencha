#include <camera/CameraShake.h>

#include <ecs/World.h>
#include <math/GradientNoise.h>
#include <presentation/HeldEffects.h>
#include <math/ResponseCurve.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr std::size_t kRotationChannel = 0;
constexpr std::size_t kTranslationChannel = 3;

Vec3d Channels(const CameraShakeChannels& kick, const CameraShakeChannels& noise, bool rotation, std::uint64_t seed,
               double x)
{
    const Vec3d& fixed = rotation ? kick.Rotation : kick.Translation;
    const Vec3d& amplitude = rotation ? noise.Rotation : noise.Translation;
    const std::size_t first = rotation ? kRotationChannel : kTranslationChannel;
    Vec3d out = fixed;
    for (std::size_t axis = 0; axis < 3; ++axis)
        if (amplitude[axis] != 0.0f)
            out[axis] += amplitude[axis] * static_cast<float>(GradientNoise(seed, first + axis, x));
    return out;
}

Vec3d Clamp(Vec3d value, float limit)
{
    for (std::size_t axis = 0; axis < 3; ++axis)
        value[axis] = std::clamp(value[axis], -limit, limit);
    return value;
}

float FalloffAt(const CameraShakeInstance& shake, Vec3d cameraPosition)
{
    if (!shake.Point || !shake.Profile.Falloff)
        return 1.0f;
    const ResponseCurve curve{ .Shape = ResponseCurveShape::Linear,
                               .Direction = ResponseCurveDirection::Falling,
                               .Low = shake.Profile.Falloff->Inner,
                               .High = shake.Profile.Falloff->Outer };
    return EvaluateResponseCurve(curve, (cameraPosition - *shake.Point).Magnitude());
}
} // namespace

CameraViewOffset EvaluateCameraShake(const CameraShakeProfile& profile, std::uint64_t seed, double elapsed,
                                     float level)
{
    if (level <= 0.0f)
        return {};
    const double x = elapsed * profile.Frequency;
    return { .Rotation = Channels(profile.Kick, profile.Noise, true, seed, x) * level,
             .Translation = Channels(profile.Kick, profile.Noise, false, seed, x) * level };
}

void CameraShakeState::Start(CameraShakeInstance shake, const CameraEffectClock& now)
{
    StartHeldEffect(Shakes, kCapacity, std::move(shake), [&](const CameraShakeInstance& running) {
        return running.Timing.Level(running.Timing.Elapsed(now)) * running.Scale;
    });
}

void CameraShakeState::Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds)
{
    ReleaseHeldEffects(Shakes, holder, tick, tickSeconds);
}

void CameraShakeState::Update(const World& world, EntityId camera, Vec3d cameraPosition, const CameraEffectClock& now)
{
    Presented = {};
    PresentedCamera = camera;
    RetireHeldEffects(Shakes, world, now);
    if (Settings.Scale <= 0.0f || !camera.IsValid())
        return;
    for (const CameraShakeInstance& shake : Shakes)
    {
        if (!CameraViewIsOwnedBy(world, camera, shake.Timing.Subject))
            continue;
        const double elapsed = shake.Timing.Elapsed(now);
        const float level = shake.Timing.Level(elapsed) * shake.Scale * FalloffAt(shake, cameraPosition);
        const CameraViewOffset one = EvaluateCameraShake(shake.Profile, shake.Seed, elapsed, level);
        Presented.Rotation += one.Rotation;
        Presented.Translation += one.Translation;
    }
    Presented.Rotation = Clamp(Presented.Rotation * Settings.Scale, Settings.MaxAngle);
    Presented.Translation = Clamp(Presented.Translation * Settings.Scale, Settings.MaxOffset);
}

CameraViewOffset CameraShakeState::OffsetFor(EntityId camera) const
{
    return camera.IsValid() && camera == PresentedCamera ? Presented : CameraViewOffset{};
}
