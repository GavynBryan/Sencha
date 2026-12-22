#pragma once

#include <authored/AuthoredAnnotations.h>
#include <camera/CameraEffectTiming.h>
#include <math/DistanceFalloff.h>
#include <math/Vec.h>

#include <optional>
#include <string>
#include <string_view>

inline constexpr std::string_view kCameraShakeType = "camera.shake";

// Camera-local amounts. Rotation is pitch, yaw, roll in degrees (positive pitch
// looks up); translation is metres along the camera's right, up and back axes.
struct SENCHA_RECORD CameraShakeChannels
{
    SENCHA_FIELD("rotation") SENCHA_LABEL("Rotation") SENCHA_TOOLTIP("Pitch, yaw and roll; positive pitch looks up.")
    SENCHA_UNITS("deg") SENCHA_OPTIONAL
    Vec3d Rotation = Vec3d::Zero();

    SENCHA_FIELD("translation") SENCHA_LABEL("Translation") SENCHA_TOOLTIP("Along the camera's right, up and back.")
    SENCHA_UNITS("m") SENCHA_OPTIONAL
    Vec3d Translation = Vec3d::Zero();

    friend bool operator==(const CameraShakeChannels&, const CameraShakeChannels&) = default;
};

// Noise oscillating at Frequency plus a kick held in one direction, both scaled
// by the envelope. See docs/gameplay/camera.md, "Camera shake".
struct SENCHA_DATA_TYPE("camera.shake", 1)
       SENCHA_LABEL("Camera shake")
       SENCHA_DESCRIPTION("Moves a view from its camera for a moment, without moving the camera.")
CameraShakeProfile
{
    SENCHA_FIELD("noise") SENCHA_LABEL("Noise") SENCHA_TOOLTIP("The most each axis oscillates.") SENCHA_OPTIONAL
    CameraShakeChannels Noise;

    SENCHA_FIELD("kick") SENCHA_LABEL("Kick") SENCHA_TOOLTIP("A fixed displacement, eased in and out by the envelope.")
    SENCHA_OPTIONAL
    CameraShakeChannels Kick;

    // Beyond 120 Hz a shake aliases at any frame rate a display presents.
    SENCHA_FIELD("frequency") SENCHA_LABEL("Frequency") SENCHA_TOOLTIP("How fast the noise oscillates.")
    SENCHA_UNITS("Hz") SENCHA_RANGE(0, 120) SENCHA_OPTIONAL
    float Frequency = 0.0f;

    SENCHA_INLINE
    CameraEnvelope Envelope;

    SENCHA_FIELD("falloff") SENCHA_LABEL("Falloff") SENCHA_TOOLTIP("How it weakens away from the point it is given.")
    std::optional<DistanceFalloff> Falloff;

    // Refuses noise with no frequency to carry it.
    static std::string Finish(CameraShakeProfile& profile);

    friend bool operator==(const CameraShakeProfile&, const CameraShakeProfile&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <camera/CameraShakeProfile.sencha.h>
#endif
